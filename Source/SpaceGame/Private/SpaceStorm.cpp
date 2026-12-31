#include "SpaceStorm.h"

#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetStorm.h"
#include "ProceduralMeshComponent.h"
#include "SpaceEyeReading.h"
#include "SpaceFlashLimit.h"
#include "SpaceOptions.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"

namespace
{
	constexpr int32 SoundRate = 24000;

	struct FThunder
	{
		TFuture<planet::storm::Thunder> Made;
		planet::storm::Thunder Ready;
		FVector Toward = FVector::UpVector;
		double Wait = 0.; // seconds since the flash
		float Power = 1.f;
		bool bReady = false;
	};

	struct FStrokes
	{
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UProceduralMeshComponent> Mesh;
		TWeakObjectPtr<UMaterialInstanceDynamic> Glow;
		TWeakObjectPtr<UDirectionalLightComponent> Lamp;
		SpaceStorm::FFlash Flash;
		float Age = 9.f, Lux = 0.f, Bright = 0.f;
		float LampNow = 0.f, Rest = 0.f; // (Rest: what is left of the flash before, going out)
		bool bLit = false, bDrawn = false, bMissing = false;
		TArray<FThunder> Waiting;
	};
	FStrokes& Strokes()
	{
		static FStrokes& S = *new FStrokes;
		return S;
	}

	float SoundLevel(UWorld& World)
	{
		static const bool bMute = FParse::Param(FCommandLine::Get(), TEXT("NoThunder")) || FParse::Param(FCommandLine::Get(), TEXT("NoSound"));
		if (bMute || !World.AllowAudioPlayback() || !FApp::CanEverRenderAudio() || IsRunningCommandlet() || GIsAutomationTesting) { return 0.f; }
		static const IConsoleVariable* Gain = IConsoleManager::Get().FindConsoleVariable(TEXT("space.FlightVolume"));
		return Gain ? FMath::Clamp(Gain->GetFloat(), 0.f, 1.5f) : .88f;
	}

	AActor* Holder(UWorld& World)
	{
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		return World.SpawnActor<AActor>(Spawn);
	}

	bool MakeMesh(FStrokes& S, UWorld& World)
	{
		if (S.Mesh.IsValid()) { return true; }
		if (S.bMissing) { return false; }
		const TCHAR* Path = TEXT("/Game/Planet/Weather/M_Lightning");
		UMaterialInterface* Look = FPackageName::DoesPackageExist(Path) ? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/Weather/M_Lightning.M_Lightning")) : nullptr;
		AActor* Owner = Look ? Holder(World) : nullptr;
		if (!Owner)
		{
			S.bMissing = true;
			UE_LOG(LogTemp, Display, TEXT("[Weather] no material for lightning, only its light and sound"));
			return false;
		}
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Owner);
		Owner->SetRootComponent(Mesh);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		Mesh->bAffectDynamicIndirectLighting = false;
		Mesh->bAffectDistanceFieldLighting = false;
		S.Glow = UMaterialInstanceDynamic::Create(Look, Mesh);
		Mesh->SetMaterial(0, S.Glow.Get());
		Mesh->SetVisibility(false);
		Mesh->RegisterComponent();
		S.Mesh = Mesh;
		return true;
	}

	bool MakeLamp(FStrokes& S, UWorld& World)
	{
		if (S.Lamp.IsValid()) { return true; }
		AActor* Owner = Holder(World);
		if (!Owner) { return false; }
		static const bool bShade = !FParse::Param(FCommandLine::Get(), TEXT("StormLightFlat"));
		UDirectionalLightComponent* Lamp = NewObject<UDirectionalLightComponent>(Owner);
		Owner->SetRootComponent(Lamp);
		Lamp->SetMobility(EComponentMobility::Movable);
		Lamp->SetIntensity(0.f);
		Lamp->SetLightColor(FLinearColor(.74f, .84f, 1.f));
		Lamp->SetCastShadows(bShade); // without them a flash shines through roofs and hills
		Lamp->SetAtmosphereSunLight(false);
		Lamp->SetForwardShadingPriority(-1);
		Lamp->SetVisibility(false);
		Lamp->RegisterComponent();
		S.Lamp = Lamp;
		return true;
	}

	// Ribbons turned to the viewer. Never thinner than a pixel or so: the light is, but what the eye keeps of it is not.
	void Draw(FStrokes& S, const std::vector<planet::storm::Piece>& Channel, const FVector& FootCm, const FVector& East, const FVector& North, const FVector& Up,
		const FVector& ViewCm, const double BaseM)
	{
		TArray<FVector> Points;
		TArray<FVector2D> Across, Along;
		TArray<int32> Index;
		const FVector Eye = ViewCm - FootCm;
		for (const planet::storm::Piece& P : Channel)
		{
			if (P.hidden) { continue; }
			const FVector A = (East * P.a.x + North * P.a.y + Up * P.a.z) * 100., B = (East * P.b.x + North * P.b.y + Up * P.b.z) * 100.;
			const FVector Side = FVector::CrossProduct(B - A, Eye - A).GetSafeNormal();
			if (Side.IsNearlyZero()) { continue; }
			const double Wide = FMath::Max(90., .0011 * FVector::Dist(Eye, A)) * (.45 + .55 * P.weight);
			// It goes dim where it enters the cloud.
			const double Shown = P.weight * (1. - FMath::SmoothStep(BaseM - 60., BaseM + 320., P.a.z));
			const int32 First = Points.Num();
			const FVector Over = (B - A).GetSafeNormal() * Wide * .35;
			Points.Append({A - Side * Wide - Over, A + Side * Wide - Over, B + Side * Wide + Over, B - Side * Wide + Over});
			Across.Append({FVector2D(-1., Shown), FVector2D(1., Shown), FVector2D(1., Shown), FVector2D(-1., Shown)});
			for (int32 I = 0; I < 4; ++I) { Along.Add(FVector2D(P.reach, 0.)); }
			Index.Append({First, First + 1, First + 2, First, First + 2, First + 3});
		}
		S.Mesh->SetWorldLocation(FootCm);
		S.Mesh->CreateMeshSection(0, Points, Index, {}, Across, Along, {}, {}, {}, {}, false);
	}

	void Play(UWorld& World, const FVector& ViewCm, FThunder& T, const float Level)
	{
		const TArrayView<const float> From(T.Ready.sound.data(), static_cast<int32>(T.Ready.sound.size()));
		if (From.IsEmpty()) { return; }
		TArray<int16> Pcm;
		Pcm.SetNumUninitialized(From.Num());
		for (int32 I = 0; I < From.Num(); ++I) { Pcm[I] = static_cast<int16>(FMath::Clamp(From[I], -1.f, 1.f) * 31000.f); }
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(GetTransientPackage());
		Wave->SetSampleRate(SoundRate);
		Wave->NumChannels = 1;
		Wave->Duration = static_cast<float>(Pcm.Num()) / SoundRate;
		Wave->bLooping = false;
		Wave->SoundGroup = SOUNDGROUP_Effects;
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * 2);
		// Its loudness is worked out already; the engine only gives it a direction.
		USoundAttenuation* Atten = NewObject<USoundAttenuation>(GetTransientPackage());
		Atten->Attenuation.bAttenuate = false;
		Atten->Attenuation.bSpatialize = true;
		UGameplayStatics::PlaySoundAtLocation(&World, Wave, ViewCm + T.Toward * 60000., Level, 1.f, 0.f, Atten);
	}
}

bool SpaceStorm::Limited()
{
	static const bool bLimited = !FParse::Param(FCommandLine::Get(), TEXT("PriorLightning"));
	return bLimited;
}

bool SpaceStorm::Slow()
{
	static const bool bAsked = FParse::Param(FCommandLine::Get(), TEXT("ReduceFlashing"));
	return Limited() && (bAsked || FSpaceOptions::Get().bReduceFlashing);
}

float SpaceStorm::Light(const FFlash& Flash, const float Age)
{
	if (Limited()) { return Flash.Power * static_cast<float>(SpaceFlashLimit::Shape(Age, Flash.Lasts, Flash.Lasts > 3.f)); }
	if (Age < 0.f || Age >= Flash.Lasts) { return 0.f; }
	const float Left = 1.f - Age / Flash.Lasts;
	return Flash.Power * Left * Left * (.25f + .75f * FMath::Square(FMath::Max(0.f, FMath::Cos(Age * Flash.Beat))));
}

void SpaceStorm::Begin(const APlanetActor& World, const FVector& ViewCm, const planet::Vec3d& At, const FFlash& Flash, const double SunDotUp)
{
	UWorld* Level = World.GetWorld();
	if (!Level) { return; }
	FStrokes& S = Strokes();
	if (S.World.Get() != Level) { S = FStrokes(); S.World = Level; }
	const double RadiusM = World.Terrain().radiusM(), LandM = FMath::Max(0., World.Terrain().heightAt(At));
	const FVector FootCm = World.FromPlanetM(At * (RadiusM + LandM));
	const double AwayM = FVector::Dist(FootCm, ViewCm) * .01;
	if (AwayM > 60000.) { return; } // from there on it is the cloud that lights up, no more
	const FVector Up = World.UpAt(FootCm);
	FVector East, North;
	Up.FindBestAxisVectors(East, North);
	const double BaseM = FMath::Max(400., Flash.BaseM - LandM);

	TSharedRef<std::vector<planet::storm::Piece>, ESPMode::ThreadSafe> Channel = MakeShared<std::vector<planet::storm::Piece>, ESPMode::ThreadSafe>(planet::storm::stroke(Flash.Seed, BaseM));
	if (AwayM < 23500. && S.Waiting.Num() < 6)
	{
		const FVector Eye = (ViewCm - FootCm) * .01;
		const planet::Vec3d Ear(Eye.Dot(East), Eye.Dot(North), Eye.Dot(Up));
		FThunder& T = S.Waiting.AddDefaulted_GetRef();
		T.Power = Flash.bGround ? 1.f : .55f * Flash.Power;
		T.Toward = (FootCm + Up * (BaseM * 60.) - ViewCm).GetSafeNormal();
		T.Made = Async(EAsyncExecution::ThreadPool, [Channel, Ear, Seed = Flash.Seed, bGround = Flash.bGround]()
		{
			if (!bGround) { std::erase_if(*Channel, [](const planet::storm::Piece& P) { return !P.hidden; }); }
			return planet::storm::thunder(*Channel, Ear, SoundRate, Seed);
		});
	}

	// The land is lit from where the flash stands in the cloud, less with every kilometre.
	const float Day = static_cast<float>(FMath::SmoothStep(-.12, .12, SunDotUp));
	const float Near = static_cast<float>(FMath::Square(2500. / (AwayM + 1500.)));
	float Lux = Flash.Power * FMath::Min(1.f, Near) * FMath::Lerp(60.f, 9000.f, Day);
	if (Limited())
	{
		if (S.Age < S.Flash.Lasts && (S.bLit || S.bDrawn) && (AwayM >= 30000. || S.bDrawn)) { return; } // the last one goes out in peace
		// (Lux is that of the light at its height: the shape already holds the flash's own strength.)
		const float Most = static_cast<float>(SpaceFlashLimit::LandLux(FSpaceEyeReading::Stops(), FSpaceEyeReading::Scene(), SpaceFlashLimit::LandMost * (Slow() ? SpaceFlashLimit::SlowPart : 1.)));
		Lux = FMath::Min(Lux, Most) / FMath::Max(Flash.Power, .01f);
		S.Rest = S.LampNow;
	}
	else if (S.Age < S.Flash.Lasts && Lux < S.Lux) { return; } // a nearer one still stands
	S.Flash = Flash;
	S.Age = 0.f;
	S.Lux = Lux;
	S.bLit = AwayM < 30000. && MakeLamp(S, *Level);
	if (S.bLit) { S.Lamp->SetWorldRotation((ViewCm - (FootCm + Up * (BaseM * 80.))).Rotation()); }
	S.bDrawn = Flash.bGround && !Slow() && MakeMesh(S, *Level);
	S.Bright = FMath::Lerp(2600.f, 90000.f, Day);
	if (Limited()) { S.Bright = FMath::Min(S.Bright, static_cast<float>(SpaceFlashLimit::BoltMost * FMath::Exp2(-FSpaceEyeReading::Stops()))); }
	if (S.bDrawn)
	{
		// (The sound may be reading the first channel by now, on its own thread.)
		Draw(S, planet::storm::stroke(Flash.Seed, BaseM), FootCm, East, North, Up, ViewCm, BaseM);
	}
	else if (S.Mesh.IsValid()) { S.Mesh->SetVisibility(false); }
	UE_LOG(LogTemp, Display, TEXT("[Weather] %s %.1f km away, %.0f lux"), Flash.bGround ? TEXT("stroke") : TEXT("flash"), AwayM * .001, S.bLit ? Lux * (Limited() ? Flash.Power : 1.f) : 0.f);
}

void SpaceStorm::Tick(UWorld& World, const FVector& ViewCm, const double Seconds, const bool bIndoors)
{
	FStrokes& S = Strokes();
	if (S.World.Get() != &World) { return; }
	if (S.bLit || S.bDrawn)
	{
		const float Now = Light(S.Flash, S.Age);
		const bool bOver = S.Age >= S.Flash.Lasts;
		if (S.bLit && S.Lamp.IsValid())
		{
			// (A new flash takes the lamp over while the last one is still going out: never in a step.)
			S.Rest *= FMath::Exp(-static_cast<float>(FMath::Min(Seconds, .1)) / .15f);
			S.LampNow = FMath::Max(Now * S.Lux, Limited() ? S.Rest : 0.f);
			S.Lamp->SetIntensity(S.LampNow);
			S.Lamp->SetVisibility(!bOver);
		}
		if (S.bDrawn && S.Mesh.IsValid() && S.Glow.IsValid())
		{
			// The leader feels its way down first, faint; then the whole channel at once.
			const float Down = FMath::Clamp(S.Age / .045f, 0.f, 1.f);
			S.Glow->SetScalarParameterValue(TEXT("Down"), Down < 1.f ? FMath::Max(.12f, Down) : 2.f);
			S.Glow->SetScalarParameterValue(TEXT("Glow"), S.Bright * (Down < 1.f ? .06f : FMath::Max(.05f, Now)));
			S.Mesh->SetVisibility(!bOver);
		}
		if (bOver) { S.bLit = S.bDrawn = false; S.LampNow = 0.f; }
		S.Age += static_cast<float>(FMath::Min(Seconds, .1));
	}
	for (int32 I = S.Waiting.Num() - 1; I >= 0; --I)
	{
		FThunder& T = S.Waiting[I];
		T.Wait += Seconds;
		if (!T.bReady && T.Made.IsValid() && T.Made.IsReady()) { T.Ready = T.Made.Consume(); T.bReady = true; }
		if (!T.bReady || T.Wait < T.Ready.delay) { continue; }
		const float Loud = SoundLevel(World) * T.Power * static_cast<float>(T.Ready.loudness) * (bIndoors ? .4f : 1.f);
		if (Loud > .004f) { Play(World, ViewCm, T, Loud); }
		S.Waiting.RemoveAtSwap(I);
	}
}
