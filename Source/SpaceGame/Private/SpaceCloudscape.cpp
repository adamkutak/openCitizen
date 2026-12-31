#include "SpaceCloudscape.h"
#include "SpaceRainSpeed.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/VolumeTexture.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PlanetActor.h"
#include "PlanetCloudMap.h"
#include "PlanetCloudNoise.h"
#include "PlanetPreview.h"
#include "PlanetWeather.h"
#include "SpaceNightAir.h"
#include "SpaceEyeReading.h"
#include "SpaceFlashLimit.h"
#include "SpaceStorm.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

// Is the engine patched (Tools/engine/patch_cloud_steps.py)? A plain one reads our coded numbers as its own: clouds torn by strides of a hundred
// steps, and no light of the sky in them. The material cannot tell: it is downloaded, and remembers the engine that it was made with.
#if __has_include("SpaceGameClouds.h")
#include "SpaceGameClouds.h"
#endif
#ifndef SPACE_GAME_CLOUDS
#define SPACE_GAME_CLOUDS 0
#endif
#ifndef SPACE_GAME_CLOUDS_TEXT
#define SPACE_GAME_CLOUDS_TEXT "without a mark"
#endif
// -PlainEngine: go the way of a plain engine on a patched one, to see that it does.
static bool Patched()
{
	static const bool bPatched = SPACE_GAME_CLOUDS > 0 && !FParse::Param(FCommandLine::Get(), TEXT("PlainEngine"));
	return bPatched;
}

namespace
{
	// Raised by hand when the map's recipe changes, so that a stored one is not used again.
	constexpr uint32 MapRecipe = 7;

	struct FAir
	{
		// Scattering per kilometre at sea level, and the height in which it thins to a third.
		FLinearColor Rayleigh = FLinearColor(.0110f, .0198f, .0440f); // more red than on Earth: the way to so near a horizon is too short to whiten by itself
		float RayleighKm = 6.f; // deep for so small a world: the sky stays blue beside the high clouds
		FLinearColor Mie = FLinearColor(.0128f, .0128f, .0128f), MieAbsorption = FLinearColor(.0014f, .0014f, .0014f);
		float MieKm = .8f, MieG = .80f;
		// Ozone keeps the twilight zenith blue and takes the green out of the low sky. The way through it is short on so small a world: twice the Earth's. Three times turns noon and the limb violet.
		float Ozone = 2.f;
		float Perspective = 1.f;
	};

	struct FLook
	{
		planet::CloudClimate Climate;
		FAir Air;
		float BaseM = 1700.f, FairM = 1150.f, TowerM = 7600.f, TopM = 11500.f, IceM = 8900.f;
		float Thick = .035f, Ice = .0011f, Shaft = .0008f, ShaftTopM = 2200.f, ShaftFootM = 0.f;
		float Erode = .42f, Edge = 4.5f, SkyFoot = .36f;
		bool bShafts = true, bDust = false;
		FLinearColor ShaftTint = FLinearColor(.90f, .92f, .94f);
		float Mist = .0015f; // per metre in the thickest morning; none on dry worlds
	};

	// Airs of their own for Vesper, Pelagos and Cinder (numbers from offline pictures), with -WorldAirs until they have been seen in the game.
	bool Own()
	{
		static const bool bOwn = FParse::Param(FCommandLine::Get(), TEXT("WorldAirs"));
		return bOwn;
	}

	// Heights are counted from the sea, or on a dry world from a datum that can lie kilometres under its plains. There the middle height of the
	// land is the ground that air, clouds and dust are told for: read from the land itself, so that another land or another size needs no new numbers.
	float FloorM(const APlanetActor& World)
	{
		struct FFloor { bool bLaid = false; double RadiusM = 0.; float M = 0.f; };
		if (World.Climate().radiusM <= 0.) { return 0.f; } // (no land yet)
		static TMap<TWeakObjectPtr<const APlanetActor>, FFloor> Floors;
		const planet::TerrainModel& Land = World.Terrain();
		FFloor& Kept = Floors.FindOrAdd(&World);
		const bool bLaid = Land.nature() != nullptr;
		if (Kept.RadiusM != Land.radiusM() || Kept.bLaid != bLaid)
		{
			constexpr int32 Many = 801;
			TArray<float> Heights;
			Heights.Reserve(Many);
			for (int32 I = 0; I < Many; ++I)
			{
				const double Z = 1. - 2. * (I + .5) / Many, Turn = I * 2.399963, Round = FMath::Sqrt(1. - Z * Z);
				Heights.Add(static_cast<float>(Land.sampleAt(planet::Vec3d(Round * FMath::Cos(Turn), Round * FMath::Sin(Turn), Z), 2000.).heightM));
			}
			Heights.Sort();
			Kept = {bLaid, Land.radiusM(), Heights[Many / 2]};
			UE_LOG(LogTemp, Display, TEXT("[Weather] world %d: the middle of its land lies %.0f m over the datum"), World.SystemPlace, Kept.M);
		}
		return Kept.M;
	}

	// Numbers told for the middle of the land, turned into what the engine wants: heights over the datum, and the air at the bottom of its shell.
	void Raise(FLook& L, const float ByM)
	{
		L.BaseM += ByM; L.TopM += ByM; L.IceM += ByM; L.ShaftTopM += ByM; L.ShaftFootM += ByM;
		const float UpKm = ByM * .001f + .65f; // (the shell begins 650 m under the datum)
		L.Air.Rayleigh *= FMath::Exp(UpKm / L.Air.RayleighKm);
		L.Air.Mie *= FMath::Exp(UpKm / L.Air.MieKm);
		L.Air.MieAbsorption *= FMath::Exp(UpKm / L.Air.MieKm);
	}

	FLook LookOf(const APlanetActor& World)
	{
		FLook L;
		const planet::WeatherClimate Wind = World.Climate();
		planet::CloudClimate& C = L.Climate;
		// Chosen for fair weather over the home valley and the beach, on a world of either size.
		C.seed = (Wind.radiusM > 800000. ? 234u : 3u) + (Wind.seed - 42u);
		C.radiusM = Wind.radiusM;
		C.hurricane = Wind.lowCentre;
		const FPlanetAtmoConfig& Old = World.Visual().Atmo;
		// Smaller worlds have the same air wrapped round a tighter curve; everything below is per world, by its kind.
		switch (World.Visual().Archetype)
		{
		case EPlanetArchetype::Earthlike:
			// From low flight the woods turned teal five kilometres off; on a clear day one sees them and their clearings much further.
			if (!FParse::Param(FCommandLine::Get(), TEXT("PriorArdenHaze"))) { L.Air.Perspective = .75f; }
			break;
		case EPlanetArchetype::Desert:
			C.humidity = 0.; C.fronts = 0.; C.storms = 0.; C.decks = 0.; C.fair = 0.; C.cirrus = .60; C.lows = 6; C.dust = 1.; // too dry for heaps
			C.dustTails = !FParse::Param(FCommandLine::Get(), TEXT("PriorDustForm"));
			// Blue air before orange sand makes mauve: from thirty kilometres up the whole desert had lost its gold. Less of it lies before the land.
			if (!FParse::Param(FCommandLine::Get(), TEXT("PriorKharisHaze"))) { L.Air.Perspective = .65f; }
			L.BaseM = 3000.f; L.FairM = 900.f; L.TowerM = 5200.f; L.TopM = 9700.f; L.IceM = 8000.f; // over the middle of the land
			L.Mist = 0.f;
			L.bDust = true; L.ShaftTopM = 2800.f; L.ShaftFootM = 0.f; L.Shaft = .005f; L.ShaftTint = FLinearColor(.82f, .59f, .29f);
			if (FParse::Param(FCommandLine::Get(), TEXT("PriorDesertAir")))
			{
				L.BaseM = 4300.f; L.TopM = 11000.f; L.IceM = 9300.f; L.ShaftTopM = 4300.f; L.ShaftFootM = 1500.f;
				L.Air.Rayleigh = FLinearColor(.0072f, .0176f, .0400f); L.Air.RayleighKm = 5.5f;
				L.Air.Mie = FLinearColor(.0780f, .0695f, .0560f); L.Air.MieAbsorption = FLinearColor(.0014f, .0045f, .0125f);
				L.Air.MieKm = 1.15f; L.Air.MieG = .72f; L.Air.Ozone = 1.f;
				break;
			}
			// Blue overhead, pale and warm towards the horizon, where one looks through a long way of dust. (Told for the datum, more than a kilometre
			// under the plains, only a sixth of the dust reached the eye, and the noon sky stood nearly black over bright sand.)
			{
				float More = 1.f;
				FParse::Value(FCommandLine::Get(), TEXT("DesertDust="), More);
				More = FMath::Clamp(More, 0.f, 8.f);
				L.Air.Rayleigh = FLinearColor(.0100f, .0217f, .0455f); L.Air.RayleighKm = 5.5f;
				// Dust of the Sahara's kind, with about 1 % hematite. (With 3 %, as on Mars, and twice as much of it, the sky turned grey and a dust
				// wall lost its folds eight kilometres off: -DesertDust=2.2 comes near that.)
				L.Air.Mie = FLinearColor(.0150f*More, .0134f*More, .0113f*More); L.Air.MieAbsorption = FLinearColor(.00014f*More, .00040f*More, .00100f*More);
				L.Air.MieKm = 1.8f; L.Air.MieG = .58f; L.Air.Ozone = 1.f;
				// Seen through the film curve and under so warm a sun that sky still came out grey: a third less dust, thrown further forward, a bluer
				// air, and ozone enough that the low sky does not turn green.
				if (!FParse::Param(FCommandLine::Get(), TEXT("PriorKharisAir")))
				{
					L.Air.Rayleigh = FLinearColor(.0098f, .0221f, .0592f);
					L.Air.Mie *= .65f; L.Air.MieAbsorption *= .65f;
					L.Air.MieG = .68f; L.Air.Ozone = 2.f;
				}
			}
			Raise(L, FloorM(World));
			break;
		case EPlanetArchetype::Alpine:
			C.humidity = .52; C.fronts = 1.1; C.storms = .35; C.decks = .8; C.cirrus = .75; C.lows = 7;
			L.BaseM = 1500.f; L.TowerM = 5200.f; L.TopM = 9000.f; L.IceM = 7400.f;
			// Thin, cold and clean: a deep teal overhead and far mountains without haze.
			if (Own()) { L.Air.Rayleigh = FLinearColor(.0052f, .0215f, .0400f); L.Air.RayleighKm = 5.f; L.Air.Mie = FLinearColor(.0070f, .0078f, .0078f); L.Air.MieAbsorption = FLinearColor(.0008f, .0008f, .0008f); L.Air.MieKm = .9f; }
			break;
		case EPlanetArchetype::Ocean:
			C.humidity = .58; C.fronts = 1.1; C.storms = 1.25; C.decks = .7; C.fair = .8; C.lows = 10;
			L.BaseM = 1200.f;
			// Moist and warm: strong blue, white at the horizon, towers that reach high.
			if (Own())
			{
				L.TowerM = 9000.f; L.TopM = 12500.f; L.IceM = 10500.f;
				L.Air.Rayleigh = FLinearColor(.0076f, .0190f, .0480f); L.Air.RayleighKm = 6.5f; L.Air.Mie = FLinearColor(.0130f, .0130f, .0132f); L.Air.MieAbsorption = FLinearColor(.0012f, .0012f, .0012f); L.Air.MieKm = 1.1f;
			}
			break;
		case EPlanetArchetype::Volcanic:
			// Smoke in the air and dark clouds of ash under a tan sky; what falls from them is ash.
			if (Own())
			{
				C.humidity = .24; C.fronts = 1.1; C.storms = .9; C.decks = .6; C.fair = 0.; C.cirrus = .45; C.lows = 6; C.swirl = 1.3;
				L.BaseM = 2200.f; L.FairM = 900.f; L.TowerM = 5200.f; L.TopM = 9500.f; L.IceM = 8000.f; L.Thick = .030f; L.Ice = .0006f; L.Shaft = .0016f; L.Mist = 0.f;
				L.ShaftTint = FLinearColor(.62f, .50f, .42f);
				L.Air.Rayleigh = FLinearColor(.0112f, .0069f, .0045f); L.Air.RayleighKm = 4.5f; L.Air.Mie = FLinearColor(.0220f, .0145f, .0090f); L.Air.MieAbsorption = FLinearColor(.0032f, .0060f, .0082f); L.Air.MieKm = 2.2f; L.Air.MieG = .76f;
				Raise(L, FloorM(World)); // (its plains lie three and a half kilometres over the datum: clouds told from there hung underground)
			}
			break;
		case EPlanetArchetype::Toxic:
			C.humidity = .9; C.decks = 1.; C.storms = .8; C.belts = 1.8; C.lows = 5;
			L.Edge = 4.f;
			break;
		default:
			break;
		}
		const EPlanetArchetype Kind = World.Visual().Archetype;
		if (Kind != EPlanetArchetype::Earthlike && Kind != EPlanetArchetype::Desert && !(Own() && (Kind == EPlanetArchetype::Alpine || Kind == EPlanetArchetype::Ocean || Kind == EPlanetArchetype::Volcanic)))
		{
			// The tint of the old air, until these worlds have been looked at one by one.
			const FLinearColor Tint = Old.RayleighTint;
			L.Air.Rayleigh = Tint * (.0463f * Old.RayleighScale);
			L.Air.Mie = L.Air.Mie * Old.MieScale;
			L.Air.MieAbsorption = L.Air.MieAbsorption * Old.MieScale;
		}
		// Numbers to try without a build.
		auto Try = [](const TCHAR* Key, auto& Value)
		{
			float V = 0.f;
			if (FParse::Value(FCommandLine::Get(), Key, V)) { Value = V; }
		};
		Try(TEXT("CloudHumidity="), C.humidity); Try(TEXT("CloudFronts="), C.fronts); Try(TEXT("CloudStorms="), C.storms);
		Try(TEXT("CloudThick="), L.Thick); Try(TEXT("CloudEdge="), L.Edge); Try(TEXT("CloudErode="), L.Erode);
		Try(TEXT("CloudFoot="), L.SkyFoot); Try(TEXT("CloudShaft="), L.Shaft); Try(TEXT("CloudMist="), L.Mist); Try(TEXT("AirHaze="), L.Air.Perspective); Try(TEXT("AirOzone="), L.Air.Ozone);
		return L;
	}

	template <typename TTexture>
	TTexture* Finished(TTexture* Made)
	{
		Made->SRGB = false;
		Made->Filter = TF_Trilinear;
		Made->NeverStream = true;
		Made->LODGroup = TEXTUREGROUP_Pixels2D;
		Made->UpdateResource();
		return Made;
	}

	void AddMip(FTexturePlatformData& Data, const int32 Level, const int32 Side, const int32 Deep, const TArray<uint8>& Bytes)
	{
		FTexture2DMipMap* Mip = Level == 0 ? &Data.Mips[0] : new FTexture2DMipMap(Side, Side, Deep);
		if (Level > 0) { Data.Mips.Add(Mip); }
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Mip->BulkData.Realloc(Bytes.Num()), Bytes.GetData(), Bytes.Num());
		Mip->BulkData.Unlock();
	}

	// Every level the mean of the one above, by faces (Deep 6, Halve false) or through the volume.
	TArray<uint8> Halved(const TArray<uint8>& From, const int32 Side, const int32 Deep, const bool bVolume)
	{
		const int32 S = Side / 2, D = bVolume ? Deep / 2 : Deep, Layers = bVolume ? 2 : 1;
		TArray<uint8> Out;
		Out.SetNumUninitialized(4 * S * S * D);
		ParallelFor(D, [&](const int32 Z)
		{
			for (int32 Y = 0; Y < S; ++Y)
			{
				for (int32 X = 0; X < S; ++X)
				{
					for (int32 Channel = 0; Channel < 4; ++Channel)
					{
						int32 Sum = 0;
						for (int32 K = 0; K < Layers; ++K)
						{
							const int32 At = 4 * (((Z * Layers + K) * Side + 2 * Y) * Side + 2 * X) + Channel;
							Sum += From[At] + From[At + 4] + From[At + 4 * Side] + From[At + 4 * Side + 4];
						}
						Out[4 * ((Z * S + Y) * S + X) + Channel] = static_cast<uint8>((Sum + 2 * Layers) / (4 * Layers));
					}
				}
			}
		});
		return Out;
	}

	struct FMap
	{
		planet::CloudClimate Climate;
		double BaseM = 0.;
		TUniquePtr<planet::CloudField> Field;
		std::vector<planet::Vec3d> Storms; // the great ones, in the axes of the map
		planet::Vec3d Great;               // the one in play
		float GreatNow = 0.f;
		TArray<TArray<uint8>> Mips;
		TStrongObjectPtr<UTextureCube> Texture;
		std::atomic<bool> bReady{false};
		// A rough map comes within seconds, the fine one in a minute or two: it is worked out beside this one and then takes its place.
		bool bRough = false;
		TSharedPtr<FMap, ESPMode::ThreadSafe> Finer;
		std::atomic<bool> bFinerReady{false};
		TSharedPtr<FMap, ESPMode::ThreadSafe> Rough; // (kept: somebody may still be reading its field)
	};

	struct FNoise
	{
		TArray<TArray<uint8>> Mips[3];
		TStrongObjectPtr<UVolumeTexture> Texture[3];
		std::atomic<bool> bReady{false};
		bool bBegun = false;
	};

	struct FStore
	{
		TMap<const APlanetActor*, TSharedPtr<FMap, ESPMode::ThreadSafe>> Maps;
		TSharedPtr<FNoise, ESPMode::ThreadSafe> Noise = MakeShared<FNoise, ESPMode::ThreadSafe>();
		const APlanetActor* Worn = nullptr; // whose map the material has now
		const APlanetActor* Known = nullptr; // whose weather has been in the sky
		float Share = 1.f, Soft = 0.f; // how much of that weather there is by now, and how blurred its map is read
		int32 QualitySet = INDEX_NONE;
		int32 TrialMode = INDEX_NONE;
		float TrialSteps = 1.f;

		// Mist: heights of the land around the viewer, asked for one place a frame.
		static constexpr int32 Places = 24;
		float LandM[Places] = {}, WaterBy[Places] = {}; // (and whether water lies there)
		planet::Vec3d MistOver = {};
		float Reason = 0.f; // for mist to lie here, 0..1: MistReason
		int32 Asked = 0;
		float MistTopM = 0.f, MistNow = 0.f;
		float AirShade = 0.f; // 1: in the shadow of a great storm
		float UnderCore = 0.f; // 1: in its downpour, where no sun reaches the air before the eye
		// The second look, worn in places. It goes on and comes off only while no storm form is shown, when both draw the same clouds.
		TStrongObjectPtr<UMaterialInstanceDynamic> StormLook;
		bool bStormWorn = false, bStormWanted = false;
		// How much cloud the sunlight has passed on its way to each place round the great storm (build_cloudscape.py): heights laid out as the
		// tiles of one picture, a few drawn a frame over the old ones. It belongs to the storm and turns with the weather, so it never moves.
		struct FLight
		{
			TStrongObjectPtr<UTextureRenderTarget2D> Map;
			TStrongObjectPtr<UMaterialInstanceDynamic> Look;
			planet::Vec3d Middle, Sun;
			int32 Cells = 0, Levels = 0, Row = 0, Next = 0;
			bool bWhole = false;
		};
		FLight Light;
		int32 Detail = 3;
		float March = 0.f; // the march's number without the volume
		planet::Vec3d Stood;
		float DustFootM = -1.f;
		// Lightning: the material shows two flashes at a time; the others of a series wait with an age below nought.
		struct FBolt { planet::Vec3d At; SpaceStorm::FFlash Flash; float Age = 9.f; bool bDeep = false; double Fit = 1.; }; // (deep: inside the great tower)
		FBolt Bolts[2];
		TArray<FBolt> Coming;
		float NextBolt = 1.f;
		SpaceFlashLimit::FLimiter Limit; // over both flashes together
		FRandomStream Dice{7719};
	};
	FStore& Store()
	{
		static FStore& S = *new FStore; // (never taken down: the engine's own objects are gone by then)
		return S;
	}

	constexpr int32 RoughSteps = 2; // halvings between the fine map and the rough one

	int32 MapSide()
	{
		int32 Side = 2048; // a texel is a kilometre and a half on a world of 1000 km radius; the map is made once and kept
		FParse::Value(FCommandLine::Get(), TEXT("CloudMapSide="), Side);
		return FMath::Clamp(static_cast<int32>(FMath::RoundUpToPowerOfTwo(Side)), 128, 2048);
	}

	FString StoredAt(const planet::CloudClimate& C, const int32 Side)
	{
		const double Numbers[] = {double(MapRecipe), double(C.seed), C.radiusM, C.humidity, C.fronts, C.storms, C.decks, C.fair, C.cirrus, C.swirl,
			double(C.lows), C.lowSize, C.belts, C.dust, C.dustTails ? 1. : 0., C.hurricane.x, C.hurricane.y, C.hurricane.z, C.hurricaneM, double(Side)};
		// (-WeatherStore=<folder>: test runs start with an empty profile each, and would work every map out again.)
		static const FString Folder = []() { FString F; return FParse::Value(FCommandLine::Get(), TEXT("WeatherStore="), F) ? F : FPaths::ProjectSavedDir() / TEXT("Weather"); }();
		return Folder / FString::Printf(TEXT("%08x.map"), FCrc::MemCrc32(Numbers, sizeof(Numbers)));
	}

	// Only so many threads at a time, the calling one among them: with all of them the land of a world just entered waited half a minute for the
	// clouds. False if it was told to stop on the way.
	template <typename FWork>
	bool Shared(const int32 Count, const int32 Lanes, const std::atomic<bool>* Stop, const FWork& Work)
	{
		std::atomic<int32> Next{0};
		ParallelFor(FMath::Clamp(Lanes, 1, Count), [&](int32)
		{
			for (int32 I; (!Stop || !*Stop) && (I = Next++) < Count;) { Work(I); }
		}, EParallelForFlags::BackgroundPriority);
		return !Stop || !*Stop;
	}

	bool WorkOut(const planet::CloudClimate& Climate, const int32 Side, const int32 Lanes, const std::atomic<bool>* Stop, TArray<uint8>& Top, const bool bKeep = true)
	{
		Top.SetNumUninitialized(24 * Side * Side);
		planet::CloudMap Weather(Climate);
		if (!Shared(64, Lanes, Stop, [&](const int32 I) { Weather.prepare(I, 64); })
			|| !Shared(6 * Side, Lanes, Stop, [&](const int32 Y) { Weather.row(Y / Side, Y % Side, Side, Top.GetData() + 4 * Side * Y); })) { return false; }
		if (!bKeep) { return true; }
		// (Written aside and then renamed: whoever finds it finds it whole.)
		const FString Path = StoredAt(Climate, Side), Aside = FString::Printf(TEXT("%s.%s"), *Path, *FGuid::NewGuid().ToString());
		if (FFileHelper::SaveArrayToFile(Top, *Aside)) { IFileManager::Get().Move(*Path, *Aside, true, true, false, true); }
		return true;
	}

	// The maps of the other worlds are worked out and stored by one quiet thread while the traveller is still at the first one.
	struct FAhead
	{
		std::atomic<bool> bStop{false}, bBusy{false};
		bool bTold = false;
	};
	FAhead& Ahead()
	{
		static FAhead& A = *new FAhead;
		return A;
	}

	const TCHAR* FormPath = TEXT("/Game/Planet/M_CloudForm");

	// The newer material, with the detail noise and the march that belong to it, where the package has it.
	bool NewForm()
	{
		static const bool bNew = (!FParse::Param(FCommandLine::Get(), TEXT("PriorStormForm")) || FParse::Param(FCommandLine::Get(), TEXT("CloudForm")))
			&& FPackageName::DoesPackageExist(FormPath);
		return bNew;
	}

	// Only round great storms, in hurricanes, on dusty worlds and from high up, where it differs from the plain one. (-CloudForm: everywhere.)
	bool InPlaces()
	{
		static const bool bPlaces = NewForm() && !FParse::Param(FCommandLine::Get(), TEXT("CloudForm"));
		return bPlaces;
	}

	// From how far off the storm form is shown: further from high up, where one sees further.
	double StormReachM(const double AltM) { return 122000. + 10. * FMath::Max(0., AltM - 8000.); }
	// It grows with the way towards it, not with time: the same at any speed, and still for whoever stands still.
	float StormShare(const double AwayM, const double AltM)
	{
		const double Reach = StormReachM(AltM);
		return static_cast<float>(1. - FMath::SmoothStep(Reach - 37000., Reach - 3000., AwayM));
	}

	void Bake(FMap& Map, const int32 Side, const int32 Lanes)
	{
		const double Began = FPlatformTime::Seconds();
		const FString Path = StoredAt(Map.Climate, Side);
		const int32 Bytes = 24 * Side * Side;
		TArray<uint8> Top;
		const bool bStored = FFileHelper::LoadFileToArray(Top, *Path, FILEREAD_Silent) && Top.Num() == Bytes;
		if (!bStored)
		{
			WorkOut(Map.Climate, Side, Lanes, nullptr, Top, !Map.bRough);
		}
		Map.Field = MakeUnique<planet::CloudField>(Side, std::vector<uint8_t>(Top.GetData(), Top.GetData() + Bytes));
		if (NewForm() && Map.Climate.storms > 0.) { Map.Storms = planet::greatStorms(*Map.Field, Map.Climate.radiusM, Map.Climate.hurricane); }
		static const bool bEase = !FParse::Param(FCommandLine::Get(), TEXT("PriorStormEdge"));
		if (bEase && Map.Climate.storms > 0. && Map.Climate.dust <= 0.)
		{
			std::vector<uint8_t> Eased(Top.GetData(), Top.GetData() + Bytes);
			planet::easeStorms(Eased, Side, Map.Climate.radiusM, Map.Climate.hurricane, Map.Climate.hurricaneM, 8000., 3500.);
			FMemory::Memcpy(Top.GetData(), Eased.data(), Bytes);
			Map.Field = MakeUnique<planet::CloudField>(Side, std::move(Eased));
		}
		Map.Mips.Add(MoveTemp(Top));
		for (int32 S = Side; S > 4; S /= 2) { Map.Mips.Add(Halved(TArray<uint8>(Map.Mips.Last()), S, 6, false)); }
		UE_LOG(LogTemp, Display, TEXT("[Weather] %smap %d %s in %.2f s"), Map.bRough ? TEXT("rough ") : TEXT(""), Side, bStored ? TEXT("read") : TEXT("worked out"), FPlatformTime::Seconds() - Began);
		Map.bReady = true;
	}

	planet::CloudNoise NoiseKind(const int32 Which)
	{
		return Which == 0 ? planet::CloudNoise::Shape : Which == 1 && NewForm() ? planet::CloudNoise::Heads : planet::CloudNoise::Detail;
	}
	// The newer material has the plain clouds in it as well, away from its storms, and those keep their own detail.
	int32 NoiseKinds() { return NewForm() ? 3 : 2; }

	void MakeNoise(FNoise& Noise)
	{
		for (int32 Which = 0; Which < NoiseKinds(); ++Which)
		{
			const int32 Side = planet::cloudNoiseSize(NoiseKind(Which));
			TArray<uint8> Top;
			Top.SetNumUninitialized(4 * Side * Side * Side);
			ParallelFor(Side, [&](const int32 Z)
			{
				planet::cloudNoiseSlice(NoiseKind(Which), Z, Top.GetData() + 4 * Side * Side * Z);
			});
			Noise.Mips[Which].Add(MoveTemp(Top));
			for (int32 S = Side; S > 2; S /= 2) { Noise.Mips[Which].Add(Halved(TArray<uint8>(Noise.Mips[Which].Last()), S, S, true)); }
		}
		Noise.bReady = true;
	}

	void SetNumber(const TCHAR* Name, const float Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name)) { Variable->Set(Value, ECVF_SetByCode); }
	}

	// While lightning burns, the pixels of a cloud that are not traced in this frame take on its light from those that are (patch_cloud_steps.py,
	// which finds the word for it in a distance of half a metre). At other times they must not: they took the grain at the rims of near clouds
	// for lightning, and grew a comb. (The second number says the same to a game cooked before 23 December.)
	void FollowFlash(const bool bLit)
	{
		static int32 Told = -1;
		static const bool bNever = FParse::Param(FCommandLine::Get(), TEXT("NoFlashFollow"));
		static const bool bSoft = !Patched() || FParse::Param(FCommandLine::Get(), TEXT("PriorCloudRead")); // for comparison: moving clouds are read softly, as before
		const int32 Now = bLit && !bNever ? 1 : 0;
		if (Told == Now) { return; }
		Told = Now;
		SetNumber(TEXT("r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection"), Now ? .0005f : bSoft ? .0001f : 0.f);
		SetNumber(TEXT("r.GeneralPurposeTweak2"), Now ? 1.f : 2.f);
	}

	// Clouds drift, and the renderer puts their picture together over many frames: it must know how far they went since the last one, or near
	// clouds are smeared along their own way. The map turns with the wind and the shapes run through it (cloud_weather.hlsl, cloud_density.hlsl).
	// (Run: heaps go six metres a second through the wind, dust three times as fast.)
	// Three times seven bits and three for the unit: patch_cloud_steps.py unpacks them.
	void FollowDrift(const planet::WeatherClimate& Region, const planet::Vec3d& Eye, const double Clock, const double Run)
	{
		static const bool bNever = SPACE_GAME_CLOUDS < 4 || !Patched() || FParse::Param(FCommandLine::Get(), TEXT("PriorCloudDrift"));
		static double Was = -1.;
		const double Dt = Clock - Was;
		Was = Clock;
		if (bNever) { return; }
		planet::Vec3d Went(0., 0., 0.);
		if (Dt > 0. && Dt < 60. && Region.radiusM > 0.)
		{
			const double Turn = Clock * Region.speedMps / Region.radiusM, C = FMath::Cos(Turn), S = FMath::Sin(Turn);
			const planet::Vec3d Shape(.62 * 6. * Run, -.47 * 6. * Run, -.21 * 6. * Run);
			Went = (planet::Vec3d(-Eye.y, Eye.x, 0.) * (Region.speedMps / Region.radiusM) + planet::Vec3d(Shape.x * C - Shape.y * S, Shape.x * S + Shape.y * C, Shape.z)) * Dt;
		}
		const FVector Cm(Went.x * 100., -Went.y * 100., Went.z * 100.);
		int32 Unit = 0;
		while (Unit < 6 && Cm.GetAbsMax() > 63. * .5 * (1 << Unit)) { ++Unit; }
		const auto Bits = [&](const double V) { return FMath::Clamp(FMath::RoundToInt32(V / (.5 * (1 << Unit))), -63, 63) + 63; };
		SetNumber(TEXT("r.VolumetricRenderTarget.MinimumDistanceKmToDisableDisoclusion"), 1000.f + static_cast<float>(Bits(Cm.X) | Bits(Cm.Y) << 7 | Bits(Cm.Z) << 14 | Unit << 21));
	}

	// The march asks the volume where fifty is added to its number (patch_cloud_steps.py).
	void SetMarch()
	{
		const FStore& All = Store();
		SetNumber(TEXT("r.VolumetricCloud.StepSizeOnZeroConservativeDensity"), All.March + (All.March >= 200.f && All.Light.bWhole ? 50.f : 0.f));
	}

	void Darken(FStore& All)
	{
		if (!All.Light.bWhole && !All.Light.Map) { return; }
		All.Light = {};
		if (All.StormLook)
		{
			All.StormLook->SetVectorParameterValue(TEXT("LightGrid"), FLinearColor(384.f, 96.f, 12.f, 0.f));
			All.StormLook->SetTextureParameterValue(TEXT("LightMap"), nullptr);
		}
		SetMarch();
	}

	// Draws the next heights of the light volume. Eye and sun in the planet's axes.
	void Kindle(FStore& All, FMap& M, UMaterialInstanceDynamic& Storm, UWorld& World, const planet::Vec3d& Eye, const planet::Vec3d& ToSun, const double Turn, const float ReachKm)
	{
		// (Off since it was filmed against the plain light rays: 3 to 8 ms dearer in most views, and no eye told the two apart.)
		static const bool bOff = !FParse::Param(FCommandLine::Get(), TEXT("CloudLight"));
		static const TStrongObjectPtr<UMaterialInterface> Base(FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_CloudLight")) ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_CloudLight.M_CloudLight")) : nullptr);
		FStore::FLight& L = All.Light;
		const double C = FMath::Cos(Turn), S = FMath::Sin(Turn);
		const planet::Vec3d Sun(ToSun.x * C + ToSun.y * S, ToSun.y * C - ToSun.x * S, ToSun.z); // turning with the weather, as the storm does
		// At night the moon is followed the old way; the volume knows one light.
		if (bOff || !Base || !FApp::CanEverRender() || !M.Texture || !All.Noise->Texture[2] || M.GreatNow <= 0.f || planet::dot(Sun, M.Great) < -.13) { Darken(All); return; }
		const int32 Cells = All.Detail >= 3 ? 512 : All.Detail == 2 ? 384 : 256, Levels = Cells / 4, Row = Cells == 512 ? 16 : Cells == 384 ? 12 : 8;
		if (!L.Map || L.Cells != Cells)
		{
			Darken(All);
			L.Cells = Cells; L.Levels = Levels; L.Row = Row;
			UTextureRenderTarget2D* Made = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
			Made->RenderTargetFormat = RTF_R16f;
			Made->ClearColor = FLinearColor::White;
			Made->Filter = TF_Bilinear;
			Made->AddressX = Made->AddressY = TA_Clamp;
			Made->bAutoGenerateMips = false;
			Made->InitAutoFormat(Cells * Row, Cells * FMath::DivideAndRoundUp(Levels, Row));
			Made->UpdateResourceImmediate(true);
			L.Map.Reset(Made);
			L.Look.Reset(UMaterialInstanceDynamic::Create(Base.Get(), GetTransientPackage()));
			L.Look->SetTextureParameterValue(TEXT("ShapeMap"), All.Noise->Texture[0].Get());
			L.Look->SetTextureParameterValue(TEXT("DetailMap"), All.Noise->Texture[1].Get());
			L.Look->SetTextureParameterValue(TEXT("PlainMap"), All.Noise->Texture[2].Get());
			UE_LOG(LogTemp, Display, TEXT("[Weather] light volume of the storm: %d x %d x %d"), Cells, Cells, Levels);
		}
		// Another storm, or the sun suddenly elsewhere: the old light tells nothing. Rays do until the new one is whole.
		const double Leap = planet::length(Sun - L.Sun);
		if (planet::length(L.Middle - M.Great) > 1.e-9 || Leap > .03)
		{
			L.Middle = M.Great; L.Next = 0; L.bWhole = false;
			L.Look->SetTextureParameterValue(TEXT("WeatherMap"), M.Texture.Get());
			SetMarch();
		}
		L.Sun = Sun;
		// Once round before the sun has moved a third of a degree, however fast its day is run.
		const int32 Wish = L.bWhole ? FMath::Clamp(FMath::CeilToInt32(Leap * Levels / .006), Levels / 64, 8) : Levels / 16;
		const int32 Most = FMath::Min3(Wish, Levels - L.Next, Row - L.Next % Row);
		for (const FScalarParameterValue& P : Storm.ScalarParameterValues) { L.Look->SetScalarParameterValueByInfo(P.ParameterInfo, P.ParameterValue); }
		for (const FVectorParameterValue& P : Storm.VectorParameterValues) { L.Look->SetVectorParameterValueByInfo(P.ParameterInfo, P.ParameterValue); }
		const auto Point = [](const planet::Vec3d& V) { return FLinearColor(static_cast<float>(V.x), static_cast<float>(V.y), static_cast<float>(V.z), 0.f); };
		FLinearColor Grid(static_cast<float>(Cells), static_cast<float>(Levels), static_cast<float>(Row), 0.f);
		const float SpanM = 40000.f, TopM = 17000.f;
		L.Look->SetVectorParameterValue(TEXT("LightGrid"), Grid);
		L.Look->SetVectorParameterValue(TEXT("LightMid"), Point(L.Middle));
		L.Look->SetVectorParameterValue(TEXT("EyeAt"), Point(Eye));
		L.Look->SetVectorParameterValue(TEXT("SunAt"), Point(ToSun));
		L.Look->SetScalarParameterValue(TEXT("AirTime"), static_cast<float>(SpaceCloudscape::Clock(&World)));
		L.Look->SetScalarParameterValue(TEXT("LightSpanM"), SpanM);
		L.Look->SetScalarParameterValue(TEXT("LightTopM"), TopM);
		L.Look->SetScalarParameterValue(TEXT("LightReachM"), ReachKm * 1000.f);
		L.Look->SetScalarParameterValue(TEXT("Opacity"), L.bWhole ? .5f : 1.f);
		FTextureRenderTargetResource* Resource = L.Map->GameThread_GetRenderTargetResource();
		if (!Resource) { return; }
		World.FlushDeferredParameterCollectionInstanceUpdates();
		ENQUEUE_RENDER_COMMAND(SpaceCloudLightBegin)([Resource](FRHICommandListImmediate& RHICmdList) { Resource->FlushDeferredResourceUpdate(RHICmdList); });
		{
			const FVector2D Whole(L.Map->SizeX, L.Map->SizeY), At(L.Next % Row * Cells, L.Next / Row * Cells), Size(Most * Cells, Cells);
			FCanvas Drawing(Resource, nullptr, &World, World.GetFeatureLevel(), FCanvas::CDM_DeferDrawing);
			FCanvasTileItem Tiles(At, L.Look->GetRenderProxy(), Size, At / Whole, (At + Size) / Whole);
			Tiles.BlendMode = SE_BLEND_Translucent;
			Drawing.DrawItem(Tiles);
			Drawing.Flush_GameThread(true);
		}
		ENQUEUE_RENDER_COMMAND(SpaceCloudLightEnd)([Resource](FRHICommandListImmediate& RHICmdList)
		{
			FRHITexture* Drawn = Resource->GetRenderTargetTexture();
			FRHITexture* Read = Resource->TextureRHI;
			if (Drawn && Read) { TransitionAndCopyTexture(RHICmdList, Drawn, Read, {}); }
		});
		L.Next += Most;
		if (L.Next >= Levels)
		{
			L.Next = 0;
			if (!L.bWhole)
			{
				L.bWhole = true;
				SetMarch();
				UE_LOG(LogTemp, Display, TEXT("[Weather] light volume whole"));
			}
		}
		Grid.A = L.bWhole ? 1.f : 0.f;
		Storm.SetTextureParameterValue(TEXT("LightMap"), L.Map.Get());
		Storm.SetVectorParameterValue(TEXT("LightMid"), Point(L.Middle));
		Storm.SetVectorParameterValue(TEXT("LightGrid"), Grid);
		Storm.SetScalarParameterValue(TEXT("LightSpanM"), SpanM);
		Storm.SetScalarParameterValue(TEXT("LightTopM"), TopM);
	}
}

UVolumeTexture* SpaceCloudscape::Shape()
{
	return Store().Noise->Texture[0].Get();
}

UMaterialInterface* SpaceCloudscape::Material()
{
	static const TCHAR* Path = TEXT("/Game/Planet/M_Cloudscape");
	static const bool bWanted = !FParse::Param(FCommandLine::Get(), TEXT("PriorSky")) && !FParse::Param(FCommandLine::Get(), TEXT("LegacyClouds"))
		&& FPackageName::DoesPackageExist(Path);
	if (bWanted && NewForm() && !InPlaces()) { return LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_CloudForm.M_CloudForm")); }
	return bWanted ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Cloudscape.M_Cloudscape")) : nullptr;
}

bool SpaceCloudscape::On()
{
	static const bool bOn = Material() != nullptr;
	return bOn;
}

const FString& SpaceCloudscape::Lacking()
{
	static const FString Names = []()
	{
		FString Out;
		for (const TCHAR* Name : {TEXT("M_Cloudscape"), TEXT("M_CloudForm"), TEXT("M_CloudLight"), TEXT("M_NightAir"), TEXT("M_StarsNight")})
		{
			const FString Path = FString(TEXT("/Game/Planet/")) + Name;
			if (!FPackageName::DoesPackageExist(Path)) { Out += FString(TEXT(" ")) + Name; continue; }
			if (!FString(Name).StartsWith(TEXT("M_Cloud"))) { continue; }
			// (The number that came last to all three: raise it to the next one when the code asks for a newer material.)
			float Known = 0.f;
			const UMaterialInterface* Made = LoadObject<UMaterialInterface>(nullptr, *(Path + TEXT(".") + Name));
			if (!Made || !Made->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("LandShade")), Known)) { Out += FString(TEXT(" ")) + Name + TEXT("(old)"); }
		}
		if (!Out.IsEmpty() && !FParse::Param(FCommandLine::Get(), TEXT("PriorSky")))
		{
			UE_LOG(LogTemp, Warning, TEXT("[Weather] THE SKY IS NOT COMPLETE, materials missing or (old):%s. %s Fetch the assets again (Docs/SETUP.md) or run the import `sky`, then cook."), *Out,
				On() ? TEXT("The new sky is shown all the same, without what came last to it.") : TEXT("The old teal air is shown."));
		}
		return Out;
	}();
	return Names;
}

void SpaceCloudscape::Prepare(const APlanetActor& World)
{
	Lacking();
	if (!On()) { return; }
	FStore& All = Store();
	if (!All.Noise->bBegun)
	{
		All.Noise->bBegun = true;
		Async(EAsyncExecution::Thread, [Noise = All.Noise]() { MakeNoise(*Noise); });
	}
	const FPlanetAtmoConfig& Atmo = World.Visual().Atmo;
	if (!Atmo.bHasAtmosphere || !Atmo.bHasClouds) { return; }
	const FLook L = LookOf(World);
	const planet::CloudClimate& Climate = L.Climate;
	TSharedPtr<FMap, ESPMode::ThreadSafe>& Map = All.Maps.FindOrAdd(&World);
	if (Map.IsValid() && Map->Climate == Climate) { return; }
	Map = MakeShared<FMap, ESPMode::ThreadSafe>();
	Map->Climate = Climate;
	Map->BaseM = L.BaseM;
	if (All.Worn == &World) { All.Worn = nullptr; }
	// The first one is made while the game loads. Later there is a picture already, and land to be built for it.
	const int32 Lanes = All.Maps.Num() <= 1 || FParse::Param(FCommandLine::Get(), TEXT("PriorWeatherBake")) ? 64 : 2;
	Ahead().bStop = true;
	Ahead().bTold = false;
	// Whoever arrives before the fine map is there meets the same weather, drawn more roughly.
	static const bool bAtOnce = FParse::Param(FCommandLine::Get(), TEXT("PriorWeatherArrival"));
	const int32 Side = MapSide(), RoughSide = Side >> RoughSteps;
	Map->bRough = !bAtOnce && RoughSide >= 128 && IFileManager::Get().FileSize(*StoredAt(Climate, Side)) != int64(24) * Side * Side;
	Async(EAsyncExecution::Thread, [Map, Side, RoughSide, Lanes]()
	{
		if (!Map->bRough) { Bake(*Map, Side, Lanes); return; }
		Bake(*Map, RoughSide, Lanes);
		const TSharedPtr<FMap, ESPMode::ThreadSafe> Finer = MakeShared<FMap, ESPMode::ThreadSafe>();
		Finer->Climate = Map->Climate;
		Finer->BaseM = Map->BaseM;
		Bake(*Finer, Side, Lanes);
		Map->Finer = Finer;
		Map->bFinerReady = true;
	});
}

void SpaceCloudscape::LookAhead(const APlanetActor& Here)
{
	static const bool bNever = FParse::Param(FCommandLine::Get(), TEXT("PriorWeatherBake")) || FParse::Param(FCommandLine::Get(), TEXT("NoWeatherAhead"));
	FAhead& A = Ahead();
	if (bNever || A.bTold || A.bBusy || !On() || !Here.GetWorld()) { return; }
	for (const auto& [World, Map] : Store().Maps) { if (Map.IsValid() && (!Map->bReady || Map->bRough)) { return; } }
	A.bTold = true;
	TArray<planet::CloudClimate> Wanted;
	for (TActorIterator<APlanetActor> It(Here.GetWorld()); It; ++It)
	{
		const FPlanetAtmoConfig& Atmo = It->Visual().Atmo;
		if (*It != &Here && Atmo.bHasAtmosphere && Atmo.bHasClouds && It->Climate().radiusM > 0. && !Store().Maps.Contains(*It)) { Wanted.Add(LookOf(**It).Climate); }
	}
	if (Wanted.IsEmpty()) { return; }
	A.bStop = false;
	A.bBusy = true;
	Async(EAsyncExecution::Thread, [Wanted = MoveTemp(Wanted), Side = MapSide()]()
	{
		FAhead& Mine = Ahead();
		for (const planet::CloudClimate& Climate : Wanted)
		{
			if (Mine.bStop) { break; }
			if (IFileManager::Get().FileSize(*StoredAt(Climate, Side)) == int64(24) * Side * Side) { continue; }
			const double Began = FPlatformTime::Seconds();
			TArray<uint8> Top;
			const bool bDone = WorkOut(Climate, Side, 1, &Mine.bStop, Top);
			UE_LOG(LogTemp, Display, TEXT("[Weather] a map for later: %s after %.1f s"), bDone ? TEXT("stored") : TEXT("put off"), FPlatformTime::Seconds() - Began);
		}
		Mine.bBusy = false;
	});
}

bool SpaceCloudscape::IsWaiting(const APlanetActor& World)
{
	const TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = Store().Maps.Find(&World);
	return On() && Map && (!(*Map)->bReady || (*Map)->bRough || Store().Known != &World || Store().Share < 1.f || Store().Soft > 0.f);
}

float SpaceCloudscape::Overhead(const APlanetActor& World, const FVector& ViewCm)
{
	const planet::CloudField* const Map = On() ? Field(World) : nullptr;
	const UWorld* const Level = World.GetWorld();
	if (!Map || !Level || World.Climate().pattern == planet::WeatherPattern::Clear) { return 0.f; }
	// What stands within a few kilometres makes most of the sky's light: the middle, and two rings about 30 and 60 degrees off the zenith.
	const planet::Vec3d Up = planet::normalized(World.ToPlanetM(ViewCm)), East = planet::normalized(planet::Vec3d(-Up.y, Up.x, 1.e-9)), North = planet::cross(Up, East);
	const double Turn = planet::weatherFrame(World.Climate(), Clock(Level)).turn, C = FMath::Cos(Turn), S = FMath::Sin(Turn), RadiusM = World.Terrain().radiusM();
	double Sum = 0., Weight = 0.;
	for (int32 I = 0; I < 13; ++I)
	{
		const double Angle = I * 6.28318 / 6. + (I > 6 ? .5236 : 0.), OffM = I == 0 ? 0. : I <= 6 ? 1200. : 3600., Share = I == 0 ? 1. : I <= 6 ? .8 : .45;
		const planet::Vec3d Way = planet::normalized(Up + (East * FMath::Cos(Angle) + North * FMath::Sin(Angle)) * (OffM / RadiusM));
		Sum += Share * Map->sample(planet::Vec3d(Way.x * C + Way.y * S, Way.y * C - Way.x * S, Way.z)).cover;
		Weight += Share;
	}
	return static_cast<float>(Sum / Weight);
}

float SpaceCloudscape::UnderTrees(const APlanetActor& World, const FVector& ViewCm, const bool bAll)
{
	constexpr int32 Places = 7;
	static float Trees[Places] = {};
	static int32 Next = 0;
	const planet::Vec3d P = World.ToPlanetM(ViewCm), Up = planet::normalized(P), East = planet::normalized(planet::Vec3d(-Up.y, Up.x, 1.e-9)), North = planet::cross(Up, East);
	const auto& Ground = World.Terrain();
	double OverM = 0.;
	const auto Ask = [&](const int32 I)
	{
		const double Angle = I * 6.28318 / 6., OffM = I == 0 ? 0. : 28.;
		const planet::Vec3d Way = planet::normalized(Up + (East * FMath::Cos(Angle) + North * FMath::Sin(Angle)) * (OffM / Ground.radiusM()));
		const auto At = Ground.sampleAt(Way);
		OverM = planet::length(P) - Ground.radiusM() - At.heightM;
		Trees[I] = At.underWater() ? 0.f : static_cast<float>(planet::groundMixAt(Ground, Way, At, Ground.slopeDegAt(Way, 3.)).forest * (1. - FMath::SmoothStep(15., 60., OverM)));
	};
	if (bAll) { for (int32 I = 0; I < Places; ++I) { Ask(I); } }
	else { Next = (Next + 1) % Places; Ask(Next); }
	float Sum = 0.f;
	for (const float T : Trees) { Sum += T; }
	return FMath::SmoothStep(.12f, .60f, Sum / Places);
}

const planet::CloudField* SpaceCloudscape::Field(const APlanetActor& World)
{
	const TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = Store().Maps.Find(&World);
	return Map && (*Map)->bReady ? (*Map)->Field.Get() : nullptr;
}

void SpaceCloudscape::Tell(planet::WeatherClimate& Region, const APlanetActor& World)
{
	const TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = Store().Maps.Find(&World);
	if (!Map || !(*Map)->bReady) { return; }
	Region.field = (*Map)->Field.Get();
	Region.cloudFloorM = (*Map)->BaseM;
	Region.dusty = (*Map)->Climate.dust > 0.;
	Region.greatStorm = (*Map)->Great * (*Map)->GreatNow;
	static const bool bOutflow = !FParse::Param(FCommandLine::Get(), TEXT("PriorGusts"));
	Region.outflow = bOutflow;
	static const bool bPriorDrizzle = FParse::Param(FCommandLine::Get(), TEXT("PriorDrizzle"));
	if (bPriorDrizzle) { Region.drizzleFrom = .36; Region.drizzleFull = .70; }
	static const bool bDustFoot = !FParse::Param(FCommandLine::Get(), TEXT("PriorDustFoot"));
	Region.dustFoot = bDustFoot;
}

void SpaceCloudscape::SetHour(const double SunUp, const double MoonUp, const double AltitudeM)
{
	static IConsoleVariable* const Way = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyAtmosphere.DistantSkyLightLUT.Altitude"));
	static const bool bPrior = !Patched() || FParse::Param(FCommandLine::Get(), TEXT("PriorCloudHour"));
	if (!Way || bPrior) { return; }
	// From space the clouds in sight have hours of their own: the material dims them from a morning's light.
	const double Sun = FMath::Lerp(SunUp, .6, FMath::SmoothStep(30000., 90000., AltitudeM));
	auto Code = [](const double Up) { return FMath::RoundToDouble((FMath::Clamp(Up, -1., 1.) + 1.) * 1024.); };
	const float Value = static_cast<float>(128. + Code(Sun) + 4096. * Code(MoonUp));
	if (Way->GetFloat() != Value) { Way->Set(Value, ECVF_SetByCode); }
}

void SpaceCloudscape::Trial(const int32 Mode, const float StepsTimes)
{
	Store().TrialMode = Mode;
	Store().TrialSteps = StepsTimes;
	Store().QualitySet = INDEX_NONE;
}

float SpaceCloudscape::ShadowReachKm(const double AltitudeM)
{
	const double Want = FMath::Clamp(16. + AltitudeM * .0034, 32., 520.);
	return static_cast<float>(32. * FMath::Pow(1.25, FMath::CeilToDouble(FMath::Loge(Want / 32.) / FMath::Loge(1.25) - 1.e-6)));
}

// (Off until its films have been judged: -SkyCapture5.)
bool SpaceCloudscape::WholeCapture()
{
	static const bool bWhole = SPACE_GAME_CLOUDS >= 5 && Patched() && FParse::Param(FCommandLine::Get(), TEXT("SkyCapture5"));
	return bWhole;
}

bool SpaceCloudscape::CloseShadeSteps() { return SPACE_GAME_CLOUDS >= 4 && Patched(); }

float SpaceCloudscape::Beams()
{
	float Strength = .45f; // (at .75 one gap between two clouds stood in a clear sky as a broad pale band)
	FParse::Value(FCommandLine::Get(), TEXT("CloudBeams="), Strength);
	return FMath::Clamp(Strength, 0.f, 1.f);
}

bool SpaceCloudscape::FitAir(USkyAtmosphereComponent& Air, const APlanetActor& World)
{
	if (!On()) { return false; }
	const FAir A = LookOf(World).Air;
	// Normalised colour and one scale, as the component wants them.
	auto Split = [](const FLinearColor& Per, FLinearColor& Colour) { const float M = FMath::Max(Per.GetMax(), 1.e-6f); Colour = Per / M; Colour.A = 1.f; return M; };
	FLinearColor Colour;
	const float Blue = Split(A.Rayleigh, Colour);
	Air.SetRayleighScattering(Colour);
	Air.SetRayleighScatteringScale(Blue);
	Air.SetRayleighExponentialDistribution(A.RayleighKm);
	const float Haze = Split(A.Mie, Colour);
	Air.SetMieScattering(Colour);
	Air.SetMieScatteringScale(Haze);
	const float Soot = Split(A.MieAbsorption, Colour);
	Air.SetMieAbsorption(Colour);
	Air.SetMieAbsorptionScale(Soot);
	Air.SetMieExponentialDistribution(A.MieKm);
	Air.SetMieAnisotropy(A.MieG);
	Air.OtherTentDistribution.TipAltitude = 14.f;
	Air.OtherTentDistribution.TipValue = 1.f;
	Air.OtherTentDistribution.Width = 8.4f;
	Air.SetOtherAbsorption(FLinearColor(.345f, 1.f, .045f));
	Air.SetOtherAbsorptionScale(.001881f * A.Ozone);
	Air.SetMultiScatteringFactor(1.f);
	Air.SetAtmosphereHeight(FMath::Max(34.f, 7.5f * A.RayleighKm)); // the limb has to end in nothing, not at an edge
	Air.SetAerialPespectiveViewDistanceScale(A.Perspective);
	return true;
}

namespace
{
	float FarKm(const APlanetActor& World)
	{
		return FMath::Max(90.f, 1.15f * FMath::Sqrt(static_cast<float>(World.Terrain().radiusM()) / 1000.f * 23.f));
	}
}

namespace { float DustAtEye = 0.f; }
namespace { float AirStill = 1.f; } // 0 in a gale or a downpour: no mist lies in the valleys then

void SpaceCloudscape::Stir(const double Shower, const double Mps, const double Seconds, const bool bAtOnce)
{
	const float Still = static_cast<float>((1. - FMath::SmoothStep(.45, .85, Shower)) * (1. - FMath::SmoothStep(7.5, 12., Mps)));
	AirStill = bAtOnce ? Still : FMath::Lerp(Still, AirStill, FMath::Exp(-static_cast<float>(Seconds) * .12f));
}

void SpaceCloudscape::Dusty(const double Dust, const double Seconds, const bool bAtOnce)
{
	// (A ship goes through the front in a second: the light follows a little later, without a step.)
	DustAtEye = bAtOnce ? static_cast<float>(Dust) : FMath::Lerp(static_cast<float>(Dust), DustAtEye, FMath::Exp(-static_cast<float>(Seconds) * 1.6f));
}

float SpaceCloudscape::DustLight()
{
	// (The captured sky lit the desert four times as bright as the brown sky one saw above it.)
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorDustLight"));
	// (Down to a fifth it was night at noon: the ground nearly black. A person there would have grown used to the dark.)
	return bPrior || !On() ? 1.f : FMath::Lerp(1.f, .42f, FMath::SmoothStep(.35f, .95f, DustAtEye));
}

double SpaceCloudscape::DustEV()
{
	// (More light on the land changed nothing in the thick of it: what one sees there is the dust, and the eye was held to the measure of a clear day.)
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorDustEye"));
	return bPrior || !On() ? 0. : 1.4 * FMath::SmoothStep(.35, .95, static_cast<double>(DustAtEye));
}

namespace { double Hidden = 0.; } // what the veil of rain or snow hides just now
void SpaceCloudscape::Veiled(const double Opacity) { Hidden = Opacity; }

void SpaceCloudscape::Swallow(UVolumetricCloudComponent& Clouds, const APlanetActor& World, const double Pour)
{
	if (!On() || !NewForm()) { return; }
	// (Ending the clouds at twelve kilometres left a ruled edge eight degrees above the horizon: the rain's own veil hides what is far now.)
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("NoSwallow"));
	Store().UnderCore = bOff ? 0.f : static_cast<float>(SpaceRainSpeed::HazeTaken(Pour, Hidden));
}

void SpaceCloudscape::Wear(UVolumetricCloudComponent& Clouds, UMaterialInstanceDynamic& Look, const APlanetActor& World, const FVector& ViewCm, const FVector& ToSun)
{
	FStore& All = Store();
	if (!On() || !InPlaces() || All.Worn != &World) { return; }
	const TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = All.Maps.Find(&World);
	UWorld* Now = World.GetWorld();
	if (!Map || !(*Map)->bReady || !Now) { return; }
	FMap& M = **Map;
	const planet::Vec3d Eye = World.ToPlanetM(ViewCm), Up = planet::normalized(Eye);
	FollowDrift(World.Climate(), Eye, Clock(Now), World.Visual().Archetype == EPlanetArchetype::Desert ? 3. : 1.);
	const double RadiusM = World.Terrain().radiusM(), AltM = planet::length(Eye) - RadiusM;
	const double Turn = planet::weatherFrame(World.Climate(), Clock(Now)).turn, C = FMath::Cos(Turn), S = FMath::Sin(Turn);
	const planet::Vec3d Over(Up.x * C + Up.y * S, Up.y * C - Up.x * S, Up.z);
	// A little further out than in, so that it does not go to and fro at the border. Its form has no weight yet at that distance.
	const double More = All.bStormWorn ? 1.12 : 1.;
	double StormM = 1.e9;
	planet::Vec3d Nearest = M.Great;
	for (const planet::Vec3d& Storm : M.Storms)
	{
		const double AwayM = planet::length(Storm - Over) * RadiusM;
		if (AwayM < StormM) { StormM = AwayM; Nearest = Storm; }
	}
	const double WhirlM = planet::length(M.Climate.hurricane) > .5 ? planet::length(planet::normalized(M.Climate.hurricane) - Over) * RadiusM - 1.45 * M.Climate.hurricaneM : 1.e9;
	All.bStormWanted = LookOf(World).bDust || AltM > 13000. / More || StormM < StormReachM(AltM) * More || WhirlM < 270000. * More;
	// Set down somewhere else at once (a jump, a new scene): nobody sees the change.
	const bool bJump = planet::length(Eye - All.Stood) > 30000.;
	All.Stood = Eye;
	if (!All.StormLook)
	{
		UMaterialInterface* Form = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_CloudForm.M_CloudForm"));
		if (!Form) { return; }
		Form->EnsureIsComplete();
		All.StormLook.Reset(UMaterialInstanceDynamic::Create(Form, GetTransientPackage()));
	}
	const bool bWorn = All.bStormWanted || (All.bStormWorn && M.GreatNow > 0.f && !bJump);
	if (bJump && bWorn) { M.Great = Nearest; M.GreatNow = StormShare(StormM, AltM); }
	if (bWorn)
	{
		UMaterialInstanceDynamic& Storm = *All.StormLook;
		for (const FScalarParameterValue& P : Look.ScalarParameterValues)
		{
			const bool bErode = P.ParameterInfo.Name == TEXT("CloudErode");
			Storm.SetScalarParameterValueByInfo(P.ParameterInfo, bErode ? P.ParameterValue / .42f : P.ParameterValue);
		}
		for (const FVectorParameterValue& P : Look.VectorParameterValues) { Storm.SetVectorParameterValueByInfo(P.ParameterInfo, P.ParameterValue); }
		// Also when it stays on from one world to the next: the next one's map may be ready only later.
		UTexture* MapNow = nullptr;
		Storm.GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("WeatherMap")), MapNow);
		if (!All.bStormWorn || Clouds.Material != All.StormLook.Get() || MapNow != M.Texture.Get())
		{
			Storm.SetTextureParameterValue(TEXT("WeatherMap"), M.Texture.Get());
			Storm.SetTextureParameterValue(TEXT("ShapeMap"), All.Noise->Texture[0].Get());
			Storm.SetTextureParameterValue(TEXT("DetailMap"), All.Noise->Texture[1].Get());
			Storm.SetTextureParameterValue(TEXT("PlainMap"), All.Noise->Texture[2].Get());
		}
		Kindle(All, M, Storm, *Now, Eye, planet::normalized(planet::Vec3d(ToSun.X, -ToSun.Y, ToSun.Z)), Turn, Clouds.ShadowTracingDistance);
	}
	else { Darken(All); }
	UMaterialInterface* Wanted = bWorn ? static_cast<UMaterialInterface*>(All.StormLook.Get()) : &Look;
	if (Clouds.Material != Wanted)
	{
		Clouds.SetMaterial(Wanted);
		All.bStormWorn = bWorn;
		All.QualitySet = INDEX_NONE; // its march goes with it
		UE_LOG(LogTemp, Display, TEXT("[Weather] storm clouds %s: storm %.0f km, hurricane %.0f km, %.1f km up"), bWorn ? TEXT("on") : TEXT("off"),
			StormM * .001, WhirlM * .001, AltM * .001);
	}
}

void SpaceCloudscape::ShadeAir(USkyAtmosphereComponent& Air, const APlanetActor& World, const double AltM)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStormAir"));
	if (!On() || bPrior) { return; }
	// In steps, as each one has the engine set up its air anew.
	const float Shade = FMath::RoundToFloat(Store().AirShade * 40.f) / 40.f;
	const float Core = FMath::RoundToFloat(Store().UnderCore * 40.f) / 40.f;
	// Seen from high up, the whole depth of the air lay over the land and turned woods and plains into one turquoise sheet: up there it counts for less.
	// Low down it stays whole, as it is what sets one ridge off from the next. (In fine steps: a coarse one shows as a jump in a steady climb.)
	static const float Aloft = [] { float V = .5f; FParse::Value(FCommandLine::Get(), TEXT("AirAloft="), V); return FParse::Param(FCommandLine::Get(), TEXT("PriorAirAloft")) ? 1.f : V; }();
	const float High = FMath::RoundToFloat(static_cast<float>(FMath::SmoothStep(2000., 12000., AltM)) * 200.f) / 200.f;
	const float Wanted = LookOf(World).Air.Perspective * FMath::Lerp(1.f, .5f, Shade) * FMath::Lerp(1.f, .06f, Core) * FMath::Lerp(1.f, Aloft, High);
	if (!FMath::IsNearlyEqual(Air.AerialPespectiveViewDistanceScale, Wanted, 1.e-3f)) { Air.SetAerialPespectiveViewDistanceScale(Wanted); }
	// The clouds take the air before them from a table that ends 96 km off: seen from orbit they had none, and their shaded sides stood black over the
	// blue. High up it is reckoned for each pixel instead. (Not low down: that way leaves out the mist near the ground.)
	static const bool bFarAir = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarCloudAir"));
	static bool bFar = false;
	if (bFarAir && bFar != (AltM > (bFar ? 17000. : 20000.)))
	{
		bFar = !bFar;
		SetNumber(TEXT("r.VolumetricCloud.HighQualityAerialPerspective"), bFar ? 1.f : 0.f);
	}
}

void SpaceCloudscape::Dress(UVolumetricCloudComponent& Clouds, UMaterialInstanceDynamic& Look, const APlanetActor& World)
{
	if (!On()) { return; }
	Prepare(World);
	const FLook L = LookOf(World);
	const planet::WeatherClimate Wind = World.Climate();
	const float Sunk = .65f; // km: the renderer's planet lies this far below the sea
	const float LowestM = L.bShafts ? -20.f : L.BaseM - 450.f; // (rain reaches the sea: from 30 m up, a bright slit stayed open on the horizon)
	Clouds.SetLayerBottomAltitude(Sunk + LowestM / 1000.f);
	Clouds.SetLayerHeight((L.TopM - LowestM) / 1000.f);
	const std::pair<const TCHAR*, float> Numbers[] = {
		{TEXT("SeaM"), static_cast<float>(Wind.radiusM)}, {TEXT("WindMps"), static_cast<float>(Wind.speedMps)},
		{TEXT("CloudBaseM"), L.BaseM}, {TEXT("CloudFairM"), L.FairM}, {TEXT("CloudTowerM"), L.TowerM}, {TEXT("CloudTopM"), L.TopM}, {TEXT("IceM"), L.IceM},
		{TEXT("CloudThick"), L.Thick}, {TEXT("CloudIce"), L.Ice}, {TEXT("RainThick"), L.Shaft}, {TEXT("ShaftTopM"), L.ShaftTopM}, {TEXT("ShaftFootM"), L.ShaftFootM},
		{TEXT("CloudErode"), NewForm() && !InPlaces() ? L.Erode / .42f : L.Erode}, {TEXT("CloudEdge"), L.Edge}, {TEXT("SkyFoot"), L.SkyFoot},
		{TEXT("ShaftOn"), L.bShafts && !FParse::Param(FCommandLine::Get(), TEXT("NoRainCurtain")) ? 1.f : 0.f}, {TEXT("DustOn"), L.bDust ? 1.f : 0.f},
		{TEXT("CoverScale"), Wind.pattern == planet::WeatherPattern::Clear ? 0.f : 1.f}};
	for (const auto& [Name, Value] : Numbers) { Look.SetScalarParameterValue(Name, Value); }
	Look.SetVectorParameterValue(TEXT("ShaftTint"), L.ShaftTint);
	// The hurricane's middle, in the axes of the map, as long as it is wide (in thousands of kilometres).
	const TSharedPtr<FMap, ESPMode::ThreadSafe>* Made = Store().Maps.Find(&World);
	const planet::CloudClimate Sky = Made ? (*Made)->Climate : planet::CloudClimate();
	const planet::Vec3d Whirl = Made && Wind.pattern != planet::WeatherPattern::Clear ? Sky.hurricane * (Sky.hurricaneM / 1.e6) : planet::Vec3d(0., 0., 0.);
	Look.SetVectorParameterValue(TEXT("Cyclone"), FLinearColor(static_cast<float>(Whirl.x), static_cast<float>(Whirl.y), static_cast<float>(Whirl.z), 0.f));
	Store().Worn = nullptr;
	Store().QualitySet = INDEX_NONE;
	UE_LOG(LogTemp, Display, TEXT("[Weather] cloudscape world=%d base=%.0fm top=%.0fm map=%d, cloud patch %d, text %s"), World.SystemPlace, L.BaseM, L.TopM, Field(World) != nullptr,
		SPACE_GAME_CLOUDS, TEXT(SPACE_GAME_CLOUDS_TEXT));
}

void SpaceCloudscape::Tick(UVolumetricCloudComponent& Clouds, UMaterialInstanceDynamic& Look, const APlanetActor& World, const int32 Quality)
{
	if (!On()) { return; }
	LookAhead(World);
	FStore& All = Store();
	if (All.Noise->bReady && !All.Noise->Texture[0])
	{
		for (int32 Which = 0; Which < NoiseKinds(); ++Which)
		{
			const int32 Side = planet::cloudNoiseSize(NoiseKind(Which));
			UVolumeTexture* Made = UVolumeTexture::CreateTransient(Side, Side, Side, PF_R8G8B8A8, Which == 0 ? TEXT("CloudShape") : Which == 1 ? TEXT("CloudDetail") : TEXT("CloudPlain"));
			for (int32 I = 0; I < All.Noise->Mips[Which].Num(); ++I) { AddMip(*Made->GetPlatformData(), I, Side >> I, Side >> I, All.Noise->Mips[Which][I]); }
			Made->AddressMode = TA_Wrap;
			All.Noise->Texture[Which].Reset(Finished(Made));
			All.Noise->Mips[Which].Empty();
		}
	}
	TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = All.Maps.Find(&World);
	if (Map && (*Map)->bFinerReady && All.Worn == &World)
	{
		const TSharedPtr<FMap, ESPMode::ThreadSafe> Rough = *Map, Finer = Rough->Finer;
		Rough->Finer.Reset();
		Finer->Rough = Rough;
		// (Its storms may stand a few kilometres from those of the rough map: the one in play goes out before the next comes on.)
		Finer->Great = Rough->Great;
		Finer->GreatNow = Rough->GreatNow;
		*Map = Finer;
		All.Worn = nullptr;
		UE_LOG(LogTemp, Display, TEXT("[Weather] the fine map takes over"));
		All.Soft = RoughSteps; // read as roughly as the one before, and then finer and finer
	}
	if (All.Worn != &World && Map && (*Map)->bReady && All.Noise->Texture[0])
	{
		FMap& M = **Map;
		if (!M.Texture)
		{
			const int32 Side = M.Field->size();
			// (No name of its own: the rough map is still in use when the fine one is made, and two of one name end the game.)
			UTextureCube* Made = UTextureCube::CreateTransient(Side, Side, PF_R8G8B8A8);
			for (int32 I = 0; I < M.Mips.Num(); ++I) { AddMip(*Made->GetPlatformData(), I, Side >> I, 1, M.Mips[I]); }
			M.Texture.Reset(Finished(Made));
			M.Mips.Empty();
		}
		Look.SetTextureParameterValue(TEXT("WeatherMap"), M.Texture.Get());
		Look.SetTextureParameterValue(TEXT("ShapeMap"), All.Noise->Texture[0].Get());
		Look.SetTextureParameterValue(TEXT("DetailMap"), All.Noise->Texture[InPlaces() ? 2 : 1].Get());
		if (All.Noise->Texture[2]) { Look.SetTextureParameterValue(TEXT("PlainMap"), All.Noise->Texture[2].Get()); }
		All.Worn = &World;
		if (All.Known != &World)
		{
			// The first sky of all is whole when the picture comes. Later there is somebody looking, and the weather gathers before their eyes.
			static const bool bJumps = FParse::Param(FCommandLine::Get(), TEXT("PriorWeatherArrival"));
			All.Share = !All.Known || bJumps ? 1.f : 0.f;
			All.Soft = 0.f;
			All.Known = &World;
		}
		// Nothing to draw until then: the stand-in textures are not weather.
		Clouds.SetVisibility(true);
	}
	else if (All.Worn != &World && Clouds.IsVisible())
	{
		Clouds.SetVisibility(false);
	}
	if (All.Worn == &World)
	{
		const float Dt = World.GetWorld() ? FMath::Min(World.GetWorld()->GetDeltaSeconds(), .1f) : .1f;
		All.Share = FMath::Min(1.f, All.Share + Dt / 7.f);
		All.Soft = FMath::Max(0.f, All.Soft - Dt * RoughSteps / 15.f);
		Look.SetScalarParameterValue(TEXT("CoverScale"), World.Climate().pattern == planet::WeatherPattern::Clear ? 0.f : FMath::SmoothStep(0.f, 1.f, All.Share));
		Look.SetScalarParameterValue(TEXT("MapSoft"), All.Soft);
	}
	if (All.QualitySet == Quality) { return; }
	All.QualitySet = All.Detail = Quality;
	// One way of marching from the ground to orbit, so that nothing changes over on the way up.
	float Spaced = 0.f, Steps = Quality >= 3 ? 330.f : Quality == 2 ? 220.f : Quality == 1 ? 150.f : 100.f, Shade = Quality >= 3 ? 10.f : Quality == 2 ? 6.f : 4.f;
	// A sixteenth of the pixels in each frame, put together at full size. (0: a quarter, at half size. 1: half size, whole in every frame, for weather run faster than life.)
	int32 Mode = FParse::Param(FCommandLine::Get(), TEXT("PriorCloudMode")) ? (Quality >= 2 ? 1 : 0) : 2;
	Look.GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("SpacedMarch")), Spaced);
	if (!Patched() || FParse::Param(FCommandLine::Get(), TEXT("PriorCloudMarch"))) { Spaced = 0.f; } // the engine's own even steps
	if (!Patched()) { UE_LOG(LogTemp, Warning, TEXT("[Weather] this engine is not patched (Docs/SETUP.md, step 3): plainer clouds")); }
	if (Spaced < .5f) { Steps *= 1.6f; } // even steps have to be more to be as fine
	FParse::Value(FCommandLine::Get(), TEXT("CloudSteps="), Steps);
	FParse::Value(FCommandLine::Get(), TEXT("CloudShade="), Shade);
	FParse::Value(FCommandLine::Get(), TEXT("CloudMode="), Mode);
	// Short steps wherever a cloud may begin (1), half as short (2), or the older march (0).
	int32 Fine = NewForm() && (!InPlaces() || All.bStormWorn) && Spaced > .5f ? (Quality >= 3 ? 1 : 2) : 0;
	FParse::Value(FCommandLine::Get(), TEXT("CloudFine="), Fine);
	if (Fine > 0 && !FString(FCommandLine::Get()).Contains(TEXT("CloudSteps="))) { Steps = 600.f; } // most rays end far earlier; with fewer the edges near by turn grainy
	// Fewer light samples where a step adds little (Tools/engine/patch_cloud_steps.py): 0 none saved, 1 hardly seen, 2 a little more, 3 longer open steps too, 4 a little of both, light rays ended early deep in a cloud, and long steps through rain far under the clouds.
	int32 Light = 4;
	FParse::Value(FCommandLine::Get(), TEXT("CloudLight="), Light);
	Light = 10 * FMath::Clamp(Light, 0, 4);
	if (All.TrialMode >= 0) { Mode = All.TrialMode; Steps *= All.TrialSteps; }
	// To the far side of the cloud layer at the limb, which is further off the larger the world.
	Clouds.SetTracingMaxDistance(FarKm(World));
	Clouds.SetTracingStartMaxDistance(20000.f);
	Clouds.SetStopTracingTransmittanceThreshold(Light == 40 ? .02f : .01f);
	Look.SetScalarParameterValue(TEXT("LandShade"), FParse::Param(FCommandLine::Get(), TEXT("PriorLandShade")) ? 0.f : 1.f); // clouds shade the land under them
	Look.SetScalarParameterValue(TEXT("ClearM"), Light == 40 ? 500.f : 400.f); // how far a ray strides past a cloud it misses
	Clouds.SetViewSampleCountScale(Steps / UVolumetricCloudComponent::BaseViewRaySampleCount);
	// The captured sky lights the land: from engine patch 5 on it sees a closed deck as the picture does.
	const bool bWholeCapture = WholeCapture();
	static const bool bCloudless = FParse::Param(FCommandLine::Get(), TEXT("NoCloudsInSkyLight")); // to look for faults: how much of the land's light comes from the captured clouds
	if (bCloudless) { Clouds.SetVisibleInRealTimeSkyCaptures(false); }
	Clouds.SetReflectionViewSampleCountScale((bWholeCapture ? 64.f : 40.f) / UVolumetricCloudComponent::BaseViewRaySampleCount);
	Clouds.SetShadowViewSampleCountScale(Shade / UVolumetricCloudComponent::BaseShadowRaySampleCount);
	// How closely the light is followed into the clouds of the captured sky, which the sea mirrors: too few steps make a small heap glare.
	static const float Mirrored = []() { float V = WholeCapture() ? .6f : .3f; FParse::Value(FCommandLine::Get(), TEXT("CloudMirrorSteps="), V); return FMath::Clamp(V, .1f, 2.f); }();
	Clouds.SetShadowReflectionViewSampleCountScale(Mirrored);
	Clouds.SetShadowTracingDistance(4.5f);
	SetNumber(TEXT("r.VolumetricCloud.ViewRaySampleMaxCount"), 1024.f);
	SetNumber(TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"), 15.f);
	FollowFlash(false);
	All.March = Spaced < .5f ? 3.f : Fine == 1 ? 203.f + Light : Fine == 2 ? 303.f + Light : 103.f;
	SetMarch();
	if (Quality >= 1 && Beams() > 0.f)
	{
		// The sky and the haze are drawn from small tables: fine enough here for a beam between two clouds.
		SetNumber(TEXT("r.SkyAtmosphere.FastSkyLUT.Width"), 384.f);
		SetNumber(TEXT("r.SkyAtmosphere.FastSkyLUT.Height"), 208.f);
		SetNumber(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.Width"), 64.f);
		SetNumber(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.DepthResolution"), 32.f);
	}
	// The table of the air ends 96 km off, but over so near a horizon clouds stand up to 170 km away: they kept too little air before them and stood out
	// like teeth, blue and white on a yellow sky. -AirTable: it reaches the far side of the cloud layer.
	static const bool bAirTable = FParse::Param(FCommandLine::Get(), TEXT("AirTable"));
	if (bAirTable) { SetNumber(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.Depth"), FMath::Max(96.f, FarKm(World))); }
	SetNumber(TEXT("r.VolumetricRenderTarget.Mode"), static_cast<float>(Mode));
	SetNumber(TEXT("r.VolumetricRenderTarget.UpsamplingMode"), 4.f);
	UE_LOG(LogTemp, Display, TEXT("[Weather] cloudscape march: spaced=%d fine=%d light=%d steps=%.0f shade=%.0f mode=%d"), Spaced > .5f, Fine, Light / 10, Steps, Shade, Mode);
}

namespace { double AheadS = 0., AheadPace = 1.; }
double SpaceCloudscape::Clock(const UWorld* World) { return (World ? World->GetTimeSeconds() : 0.) + AheadS; }
void SpaceCloudscape::RunAhead(const double Seconds, const double Pace) { AheadS = Seconds; AheadPace = Pace; }
double SpaceCloudscape::Pace() { return AheadPace; }

// Mist asks for a reason: ground hollow enough for the night's cold air to run together, or water near by, and a night that was clear, or rain that
// has just gone by. Wind and rain now are asked elsewhere (AirStill). Over a town's stone, warm from the day and dry, a trace is
// left, whatever the ground: the thin warm haze that sets its far streets behind the near ones.
static float MistReason(const APlanetActor& World, const planet::Vec3d& Up, const TArray<float, TInlineAllocator<24>>& Low, const float WaterNear)
{
	const planet::TerrainModel& Land = World.Terrain();
	const double RadiusM = Land.radiusM(), Now = SpaceCloudscape::Clock(World.GetWorld());
	const double Hollow = FMath::SmoothStep(25., 110., static_cast<double>(Low[Low.Num() * 3 / 4] - FMath::Max(Low[2], 0.f)));
	const double Place = 1. - (1. - Hollow) * (1. - WaterNear);
	double Cloud = 0., Rain = 0.;
	for (const double Hours : {2., 4., 7.})
	{
		const planet::Weather Then = planet::weatherAt(World.Climate(), Up * (RadiusM + FMath::Max(Low[Low.Num() / 2], 0.f) + 2.), Now - Hours * 3600.);
		Cloud += Then.cloud / 3.;
		Rain = FMath::Max(Rain, Then.shower);
	}
	const double Night = FMath::Max(1. - FMath::SmoothStep(.45, .85, Cloud), .8 * FMath::SmoothStep(.10, .45, Rain));
	const double Cool = 1. - FMath::SmoothStep(17., 25., Land.temperatureAt(Up, FMath::Max(Low[Low.Num() / 2], 0.f)));
	// A town keeps a trace of it. With an older engine patch it has none: there, walls a few metres off take an ochre film from it. (Off until its own pair has been seen: -TownMist.)
	static const bool bTownMist = FParse::Param(FCommandLine::Get(), TEXT("TownMist")) && SpaceCloudscape::CloseShadeSteps();
	double Town = 0.;
	for (const planet::TerrainModel::Site& Site : Land.sites())
	{
		const double Wide = FMath::Max(Site.radiusM, Site.terraceMaxReachM);
		const double Away = planet::length(Site.dir - Up) * RadiusM - Wide;
		Town = FMath::Max(Town, bTownMist ? FMath::SmoothStep(180., 450., Wide) * (1. - FMath::SmoothStep(0., 900., Away)) : 1. - FMath::SmoothStep(1200., 3000., Away));
	}
	static double Said = -100.;
	if (Now - Said > 20. || Now < Said)
	{
		Said = Now;
		UE_LOG(LogTemp, Display, TEXT("[Weather] mist: hollow %.2f, water %.2f, night %.2f (cloud %.2f, rain %.2f), cool %.2f, town %.2f"), Hollow, WaterNear, Night, Cloud, Rain, Cool, Town);
	}
	return static_cast<float>(FMath::Lerp(Place * Cool, bTownMist ? .16 : 0., Town) * Night);
}

void SpaceCloudscape::Live(UMaterialInstanceDynamic& Look, const APlanetActor& World, const FVector& ViewCm, const double SunDotUp, const double Seconds)
{
	if (!On()) { return; }
	FStore& All = Store();
	Look.SetScalarParameterValue(TEXT("AirAhead"), static_cast<float>(AheadS));
	static const float FlashInSky = FParse::Param(FCommandLine::Get(), TEXT("FlashInSky")) ? 1.f : 0.f; // for comparison: flashes in the light of the sky, as before
	Look.SetScalarParameterValue(TEXT("FlashInSky"), FlashInSky);
	static const float GlareInSky = [] { float V = 1.f; FParse::Value(FCommandLine::Get(), TEXT("GlareInSky="), V); return V; }(); // to be judged: 0 keeps the blaze of the sun behind thin cloud out of the light of the sky
	Look.SetScalarParameterValue(TEXT("GlareInSky"), GlareInSky);
	static const float PaleMist = FParse::Param(FCommandLine::Get(), TEXT("KhakiMist")) ? 0.f : 1.f; // morning mist is white-grey, warm only towards the sun (in khaki it was taken for dust)
	Look.SetScalarParameterValue(TEXT("PaleMist"), PaleMist);
	static const float ShieldShade = FParse::Param(FCommandLine::Get(), TEXT("PriorShieldShade")) ? 0.f : 1.f; // for comparison: small clouds under the great storm's ice in full sun
	Look.SetScalarParameterValue(TEXT("ShieldShade"), ShieldShade);
	const planet::Vec3d Eye = World.ToPlanetM(ViewCm), Up = planet::normalized(Eye);
	const double RadiusM = World.Terrain().radiusM(), AltM = planet::length(Eye) - RadiusM;
	planet::Vec3d East = planet::cross(planet::Vec3d(0., 0., 1.), Up);
	East = planet::length(East) < 1.e-3 ? planet::Vec3d(1., 0., 0.) : planet::normalized(East);
	const planet::Vec3d North = planet::cross(Up, East);
	auto Near = [&](const double AwayM, const double Turn)
	{
		return planet::normalized(Up + (East * FMath::Cos(Turn) + North * FMath::Sin(Turn)) * (AwayM / RadiusM));
	};

	if (const FLook Dust = LookOf(World); Dust.bDust && All.DustFootM >= 0.f)
	{
		Look.SetScalarParameterValue(TEXT("ShaftFootM"), All.DustFootM);
		Look.SetScalarParameterValue(TEXT("ShaftTopM"), All.DustFootM + Dust.ShaftTopM - Dust.ShaftFootM);
	}
	Look.SetScalarParameterValue(TEXT("SkyWide"), static_cast<float>(FMath::SmoothStep(30000., 90000., AltM)));

	// The mist fills the low quarter of the land around, and its top is level like that of a lake.
	const bool bMisty = World.Terrain().radiusM() > 0. && AltM < 9000.;
	float Wanted = 0.f;
	if (bMisty)
	{
		const bool bLeapt = planet::length(Up - All.MistOver) * RadiusM > 3000.; // set down somewhere else: ask all of it anew
		const bool bFirst = bLeapt || (All.MistNow <= 0.f && All.Asked < FStore::Places);
		All.MistOver = Up;
		for (int32 Go = 0; Go < (bFirst ? FStore::Places : 1); ++Go)
		{
			const int32 I = All.Asked++ % FStore::Places;
			const planet::TerrainSample There = World.Terrain().sampleAt(Near(I % 3 == 0 ? 900. : I % 3 == 1 ? 2800. : 6500., I * 2.399963));
			All.LandM[I] = static_cast<float>(There.heightM);
			// (The open sea gives little: its air is moved, and as warm by night as by day.)
			All.WaterBy[I] = There.underWater() ? (There.waterHeightM > 3. ? 1.f : .25f) : 1.f - static_cast<float>(FMath::SmoothStep(60., 500., There.bankM()));
		}
		TArray<float, TInlineAllocator<FStore::Places>> Low(All.LandM, FStore::Places);
		Low.Sort();
		const float TopM = FMath::Max(Low[FStore::Places / 4], 0.f) + 62.f;
		// A dust storm stands on the desert, wherever that lies: a wall a mile and more high, not one lost in the ground.
		const float FloorM = FMath::Max(Low[FStore::Places / 2] - 80.f, 0.f);
		All.DustFootM = bFirst || FMath::Abs(FloorM - All.DustFootM) > 2500.f ? FloorM : FMath::FInterpTo(All.DustFootM, FloorM, static_cast<float>(Seconds), .08f);
		All.MistTopM = bFirst || FMath::Abs(TopM - All.MistTopM) > 700.f ? TopM : FMath::FInterpTo(All.MistTopM, TopM, static_cast<float>(Seconds), .12f);
		// Gathers in the night, is thickest at first light and has burnt off by mid-morning.
		const float Thickest = LookOf(World).Mist;
		const float ByHour = static_cast<float>(FMath::SmoothStep(-.42, -.06, SunDotUp) * (1. - FMath::SmoothStep(.07, .30, SunDotUp)));
		// (It lay in the valleys through a snowstorm as well, and glowed there on one side of the picture as if the sun were out.)
		static const bool bPriorStill = FParse::Param(FCommandLine::Get(), TEXT("PriorStormMist"));
		static const bool bPriorReason = FParse::Param(FCommandLine::Get(), TEXT("PriorMistReason"));
		if (!bPriorReason && Thickest * ByHour > 1.e-7f && AltM < 9000. && (bFirst || All.Asked % 12 == 0))
		{
			float Water = 0.f;
			for (const float One : All.WaterBy) { Water += One; }
			const float Reason = MistReason(World, Up, Low, FMath::Min(1.f, Water * 4.f / FStore::Places));
			All.Reason = bFirst ? Reason : FMath::Lerp(All.Reason, Reason, .06f);
		}
		Wanted = Thickest * ByHour * (bPriorStill ? 1.f : AirStill) * (bPriorReason ? 1.f : All.Reason) * static_cast<float>(1. - FMath::SmoothStep(4500., 9000., AltM));
	}
	else
	{
		All.Asked = 0;
	}
	All.MistNow = Wanted < 1.e-6f ? 0.f : Wanted;
	Look.SetScalarParameterValue(TEXT("MistThick"), All.MistNow);
	Look.SetScalarParameterValue(TEXT("MistTopM"), All.MistTopM);

	planet::Vec3d Core; // a place inside the great tower, behind the side of it that faces the viewer
	bool bCore = false;
	double GreatAwayM = 1.e9; // to the middle of the great storm
	// The great storm nearest to the viewer has a form of its own. One fades out before the next is chosen, so none ever jumps.
	const UWorld* Now = World.GetWorld();
	if (const TSharedPtr<FMap, ESPMode::ThreadSafe>* Map = All.Maps.Find(&World); Map && (*Map)->bReady && !(*Map)->Storms.empty() && Now)
	{
		FMap& M = **Map;
		const double Turn = planet::weatherFrame(World.Climate(), Clock(Now)).turn, C = FMath::Cos(Turn), S = FMath::Sin(Turn);
		const planet::Vec3d Over(Up.x * C + Up.y * S, Up.y * C - Up.x * S, Up.z);
		const planet::Vec3d* Nearest = &M.Storms[0];
		for (const planet::Vec3d& Storm : M.Storms) { if (planet::dot(Storm, Over) > planet::dot(*Nearest, Over)) { Nearest = &Storm; } }
		const bool bSame = planet::length(*Nearest - M.Great) < 1.e-9;
		const bool bUnseen = M.GreatNow <= 0.f || planet::length(M.Great - Over) * RadiusM > FMath::Sqrt(2. * RadiusM * FMath::Max(AltM, 0.)) + 520000.;
		if (InPlaces() && !All.bStormWorn) { M.Great = *Nearest; M.GreatNow = 0.f; }
		else if (InPlaces())
		{
			if (M.GreatNow <= 0.f) { M.Great = *Nearest; }
			const bool bStays = All.bStormWanted && planet::length(*Nearest - M.Great) < 1.e-9;
			const float Share = bStays ? StormShare(planet::length(M.Great - Over) * RadiusM, AltM) : 0.f, Most = static_cast<float>(FMath::Min(Seconds, .1)) * (bStays ? .3f : .08f);
			M.GreatNow += FMath::Clamp(Share - M.GreatNow, -Most, Most);
		}
		else if (!bSame && bUnseen)
		{
			// Come upon already standing, unless it would be seen to appear.
			M.GreatNow = planet::length(*Nearest - Over) * RadiusM > 200000. || planet::length(M.Great) < .5 || Seconds <= 0. ? 1.f : 0.f;
			M.Great = *Nearest;
		}
		else { M.GreatNow = FMath::Clamp(M.GreatNow + static_cast<float>(FMath::Min(Seconds, .1)) * (bSame ? .02f : -.05f), 0.f, 1.f); }
		const planet::Vec3d Shown = M.Great * M.GreatNow;
		Look.SetVectorParameterValue(TEXT("Hero"), FLinearColor(static_cast<float>(Shown.x), static_cast<float>(Shown.y), static_cast<float>(Shown.z), 0.f));
		const double AwayM = planet::length(M.Great - Over) * RadiusM;
		if (M.GreatNow > .5f) { GreatAwayM = AwayM; }
		if (M.GreatNow > .5f && AwayM < 110000. && AltM < 12000.)
		{
			const planet::Vec3d Middle(M.Great.x * C - M.Great.y * S, M.Great.y * C + M.Great.x * S, M.Great.z);
			Core = planet::normalized(Middle + (Up - Middle) * (4400. / FMath::Max(AwayM, 9000.)));
			bCore = true;
		}
		All.AirShade = M.GreatNow * static_cast<float>(FMath::SmoothStep(-95000., -35000., -AwayM) * (1. - FMath::SmoothStep(9000., 22000., AltM)));
	}

	// Lightning. From the ground the storms within sight, from orbit those of the whole face below. A storm works itself up:
	// a few flashes inside the cloud, near each other, each brighter than the last, and then often one that reaches the ground.
	const float Dt = static_cast<float>(FMath::Min(Seconds, .1));
	const UWorld* Level = World.GetWorld();
	const bool bLimited = SpaceStorm::Limited(), bSlow = SpaceStorm::Slow();
	if (bLimited) { FSpaceEyeReading::Begin(); }
	const double Stops = FSpaceEyeReading::Stops();
	// (In the great storm the eye stands in rain and cloud from the land up to its ice: it sees a kilometre or two, not the flash itself.)
	const double Uncut = All.Limit.Brake;
	const double Quiet = All.Limit.Watch(Stops, FSpaceEyeReading::Scene(), Dt);
	if (Uncut >= 1. && All.Limit.Brake < 1.) { UE_LOG(LogTemp, Display, TEXT("[Weather] flash cut by the hard stop: the eye measured %.2f stops, %.2f before it"), FSpaceEyeReading::Scene(), Quiet); }
	const SpaceFlashLimit::FEye Sight{Stops, SpaceFlashLimit::BaseOf(Stops, Quiet), (1. - FMath::SmoothStep(14000., 20000., GreatAwayM)) * (1. - FMath::SmoothStep(8000., 11000., AltM))};
	// Up in the cloud itself a flash has no place: the whole picture only turned an even grey, however strong or weak it was. There it is heard, not seen.
	static const bool bInside = FParse::Param(FCommandLine::Get(), TEXT("FlashInside")); // to be judged: with it
	const double Outside = bLimited && !bInside ? 1. - Sight.Murk * FMath::SmoothStep(-500., -100., AltM - LookOf(World).BaseM) : 1.;
	const FLook Kind = LookOf(World);
	// Every third series under a great storm is inside its tower, which glows from it: the others are mostly hidden behind so much cloud.
	static const bool bNoCore = FParse::Param(FCommandLine::Get(), TEXT("NoStrikesInside")); // a third of them inside the great tower, which then glows from within
	auto Series = [&](const planet::Vec3d& Drawn)
	{
		// (An older storm material does not know how to spread it, and would burn white.)
		FLinearColor Known;
		const bool bKnown = bCore && !bNoCore && All.StormLook.IsValid() && All.StormLook->Parent
			&& All.StormLook->Parent->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("FlashDeep")), Known);
		const bool bDeep = bKnown && All.Dice.FRand() < .34f;
		const planet::Vec3d Middle = bDeep ? Core : Drawn;
		const int32 Count = bSlow ? 1 : All.Dice.RandRange(2, 5);
		float Wait = 0.f;
		for (int32 I = 0; I < Count; ++I)
		{
			FStore::FBolt& Bolt = All.Coming.AddDefaulted_GetRef();
			const bool bLast = I == Count - 1;
			const double Off = bLast ? 0. : 2600. / RadiusM;
			Bolt.At = planet::normalized(Middle + (East * All.Dice.FRandRange(-1.f, 1.f) + North * All.Dice.FRandRange(-1.f, 1.f)) * Off);
			Bolt.Age = -Wait;
			Bolt.bDeep = bDeep;
			Bolt.Flash.bGround = bLast && All.Dice.FRand() < .7f;
			Bolt.Flash.Power = bLast ? 1.f : FMath::Lerp(.22f, .7f, static_cast<float>(I) / Count);
			Bolt.Flash.Lasts = bLast ? All.Dice.FRandRange(.4f, .8f) : All.Dice.FRandRange(.12f, .34f);
			Bolt.Flash.Beat = All.Dice.FRandRange(14.f, 34.f);
			if (bLimited) { Bolt.Flash.Lasts = static_cast<float>(SpaceFlashLimit::Lasts(bSlow, bLast ? 2. * Bolt.Flash.Lasts : 0.)); } // (one rise and one fall, no beat)
			Bolt.Flash.BaseM = Kind.BaseM;
			Bolt.Flash.Seed = All.Dice.GetUnsignedInt();
			Wait += All.Dice.FRandRange(.06f, .7f) * (I == Count - 2 ? .5f : 1.f);
		}
	};
	// For a take: a storm this far ahead of the viewer, at once and again every few seconds.
	static const float AheadKm = []() { float V = 0.f; FParse::Value(FCommandLine::Get(), TEXT("StormStrikeAt="), V); return V; }();
	static const float AheadTurn = []() { float V = 0.f; FParse::Value(FCommandLine::Get(), TEXT("StormStrikeHeading="), V); return FMath::DegreesToRadians(90.f - V); }();
	static const bool bNoLightning = FParse::Param(FCommandLine::Get(), TEXT("NoLightning")); // for comparison
	All.NextBolt = bNoLightning ? 1.f : All.NextBolt - Dt;
	if (bLimited && AltM < 60000. && !All.Coming.IsEmpty()) { All.NextBolt = FMath::Max(All.NextBolt, 1.8f); } // the stroke at the end of a series dies away first
	if (All.NextBolt <= 0.f && Level && !Kind.bDust && All.Coming.IsEmpty() && AheadKm > 0.f)
	{
		Series(Near(AheadKm * 1000., AheadTurn + All.Dice.FRandRange(-.3f, .3f)));
		All.NextBolt = 2.5f;
	}
	else if (All.NextBolt <= 0.f && Level && !Kind.bDust && All.Coming.IsEmpty() && Field(World))
	{
		const bool bNightOrbit = SpaceNightAir::On() && AltM > 60000. && SunDotUp < .5; // from orbit the dark side flickers all the time
		All.NextBolt = bNightOrbit ? All.Dice.FRandRange(.05f, .3f) : All.Dice.FRandRange(.12f, .6f);
		const planet::WeatherClimate Air = World.Climate();
		const double ReachM = FMath::Clamp(FMath::Sqrt(2. * RadiusM * FMath::Max(AltM, 0.)) + 45000., 60000., RadiusM * 1.2);
		for (int32 Go = 0, Tries = bNightOrbit ? 40 : 10; Go < Tries; ++Go)
		{
			const planet::Vec3d At = Near(ReachM * FMath::Sqrt(All.Dice.FRand()), All.Dice.FRand() * 6.28318);
			const planet::Weather Storm = planet::weatherAt(Air, At * (RadiusM + 20.), Clock(Level));
			if (Storm.shower < .62 || Storm.lift < .45) { continue; }
			Series(At);
			// Near storms are rare in the draw, wide ones are not: a pause that keeps the count natural from everywhere.
			All.NextBolt = bNightOrbit ? All.Dice.FRandRange(.05f, .7f) : All.Dice.FRandRange(1.2f, AltM > 60000. ? 2.2f : 9.f);
			break;
		}
	}
	// By day only: with 1 it was a pale patch. (In full sun a flash far off is hardly seen, and there it stayed behind for a second as a row of
	// squares: only a sixteenth of the picture is new in each frame. Under a great storm it is dusk, and there it keeps its strength.)
	static const bool bPriorDayFlash = FParse::Param(FCommandLine::Get(), TEXT("PriorDayFlash"));
	const double Sunny = bPriorDayFlash ? 0. : FMath::SmoothStep(.05, .3, SunDotUp) * (1. - FMath::Clamp(static_cast<double>(All.AirShade), 0., 1.));
	static const double DayFlashBy = []() { float V = 2.5f; FParse::Value(FCommandLine::Get(), TEXT("DayFlash="), V); return V; }();
	const double DayFlash = FMath::Lerp(1., DayFlashBy, FMath::SmoothStep(-.05, .12, SunDotUp));
	// What the material is told for a flash at its height: bright enough to show by day, without turning the night white. (Deep in the tower its
	// light has all that cloud to get through.)
	auto Full = [&](const FStore::FBolt& Bolt)
	{
		return FMath::Lerp(260., 14000., FMath::Max(FMath::SmoothStep(-.12, .12, SunDotUp), SpaceNightAir::Lift(AltM) / 128.)) * (1. - .92 * Sunny) * DayFlash
			* (Bolt.bDeep ? FMath::Lerp(10., 30., FMath::SmoothStep(-.05, .12, SunDotUp)) : 1.);
	};
	auto Glow = [&](const FStore::FBolt& Bolt, const double Light)
	{
		// (Where the material puts it over the base of the cloud, the nearer of its two heights; from high up it stands higher and spreads wider.)
		const double Over = FMath::Max(FMath::SmoothStep(12000., 60000., AltM), Bolt.bDeep ? 1. : 0.);
		const double OutM = RadiusM + Kind.BaseM + FMath::Lerp(FMath::Clamp(AltM - Kind.BaseM, 2300., 3400.), FMath::Clamp(AltM - Kind.BaseM, 6200., 7000.), Over);
		return SpaceFlashLimit::FGlow{Light, planet::length(Bolt.At * OutM - Up * (RadiusM + AltM)), Over};
	};
	for (int32 I = All.Coming.Num() - 1; I >= 0; --I)
	{
		All.Coming[I].Age += Dt;
		if (All.Coming[I].Age < 0.f) { continue; }
		if (bLimited)
		{
			// (No word from the eye yet, too soon after the last one, or another has waited longer.)
			const float Waited = All.Coming[I].Age;
			if (Stops < -25. || !All.Limit.May(bSlow) || All.Coming.ContainsByPredicate([Waited](const FStore::FBolt& Other) { return Other.Age > Waited; })) { continue; }
		}
		for (FStore::FBolt& Bolt : All.Bolts)
		{
			if (Bolt.Age < Bolt.Flash.Lasts && (bLimited || All.Coming[I].Age < .15f)) { continue; } // both are lit: a moment's wait
			Bolt = All.Coming[I];
			Bolt.Age = 0.f;
			if (bLimited)
			{
				// Turned down once and for all to what the picture bears, so that it keeps its soft rise and fall.
				const SpaceFlashLimit::FGlow Peak = Glow(Bolt, Full(Bolt) * Bolt.Flash.Power);
				Bolt.Fit = SpaceFlashLimit::Part(Peak, {}, Sight, SpaceFlashLimit::CloudMost * (bSlow ? SpaceFlashLimit::SlowPart : 1.));
				All.Limit.Began();
				UE_LOG(LogTemp, Display, TEXT("[Weather] flash held to %.5f of its light, %.1f km from the eye%s, eye %.2f stops, dark %.4f, murk %.2f, storm %.1f km, shown %.2f, brake %.3f, eye at %.0f m, base %.0f m"), Bolt.Fit, Peak.AwayM * .001, Bolt.bDeep ? TEXT(", deep") : TEXT(""), Stops, Sight.Base, Sight.Murk, GreatAwayM * .001, Outside, All.Limit.Brake, AltM, Kind.BaseM);
			}
			SpaceStorm::Begin(World, ViewCm, Bolt.At, Bolt.Flash, SunDotUp);
			All.Coming.RemoveAt(I);
			break;
		}
	}
	double Power[2];
	for (int32 I = 0; I < 2; ++I) { Power[I] = SpaceStorm::Light(All.Bolts[I].Flash, All.Bolts[I].Age) * Full(All.Bolts[I]) * All.Bolts[I].Fit * Outside; }
	const double By = bLimited ? All.Limit.Tick(Glow(All.Bolts[0], Power[0]), Glow(All.Bolts[1], Power[1]), Sight, Dt, bSlow) : 1.;
	for (int32 I = 0; I < 2; ++I)
	{
		FStore::FBolt& Bolt = All.Bolts[I];
		Bolt.Age += Dt;
		const planet::Vec3d V = Bolt.At * (Power[I] * By);
		Look.SetVectorParameterValue(I == 0 ? TEXT("FlashA") : TEXT("FlashB"), FLinearColor(static_cast<float>(V.x), static_cast<float>(V.y), static_cast<float>(V.z), 0.f));
	}
	Look.SetVectorParameterValue(TEXT("FlashDeep"), FLinearColor(All.Bolts[0].bDeep ? 1.f : 0.f, All.Bolts[1].bDeep ? 1.f : 0.f, 0.f, 0.f));
	// Only in the dark: by day a flash hardly changes a sunlit cloud, and following it broke the bright edges into blocks. Under a great storm
	// it is dark by day too, and there nobody ever saw a flash: it is at its brightest for three frames, and the picture takes sixteen.
	static const bool bPriorFollow = FParse::Param(FCommandLine::Get(), TEXT("PriorDayFollow"));
	const bool bDark = SunDotUp < (AltM > 60000. ? .5 : .05) || (!bPriorFollow && All.AirShade > .35f);
	bool bLit = false;
	for (const FStore::FBolt& Bolt : All.Bolts) { bLit |= bDark && Bolt.Age < Bolt.Flash.Lasts + .1f; }
	FollowFlash(bLit);
}
