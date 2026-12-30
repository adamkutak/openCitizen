#include "SpaceGameMode.h"

#include "SpaceDailyRain.h"
#include "Engine/World.h"
#include "Components/DecalComponent.h"
#include "Components/PostProcessComponent.h"
#include "Engine/Texture2D.h"
#include "RHITypes.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetPrecipitation.h"
#include "PlanetScatter.h"
#include "PlanetStorm.h"
#include "PlanetSurface.h"
#include "PlanetUnreal.h"
#include "ProceduralMeshComponent.h"
#include "SpaceCharacter.h"
#include "SpaceGroundPressure.h"
#include "SpaceOptions.h"
#include "SpaceShip.h"
#include "SpaceCloudscape.h"
#include "SpaceDaylight.h"
#include "SpaceRainSpeed.h"
#include "SpaceStorm.h"

namespace
{
	TAutoConsoleVariable<float> LocalFallGain(TEXT("space.Precipitation"), 1.f,
		TEXT("Local rain and snow visibility. Zero disables the particle draw, wetting and mist are independent."));

	template<typename T>
	T* LoadWeatherAsset(const TCHAR* Name)
	{
		const FString Path = FString(TEXT("/Game/Planet/Weather/")) + Name;
		return FPackageName::DoesPackageExist(Path) ? LoadObject<T>(nullptr, *(Path + TEXT(".") + Name)) : nullptr;
	}
}

// All particles, including splashes, share one local-space mesh and draw.
// The camera translates through the field. Turning never rotates the field.
struct FSpacePrecipitation
{
	~FSpacePrecipitation() { FWorldDelegates::OnWorldPostActorTick.Remove(Following); }
	using FParticle = planet::precipitation::Particle;
	static constexpr int32 Quads = 6800;
	static constexpr int32 Columns = 23;
	static constexpr int32 Centre = Columns / 2;
	static constexpr double Step = 1.48;
	struct FColumn
	{
		FIntPoint Cell = FIntPoint(MAX_int32, MAX_int32);
		double Expiry = 0.;
		double Top = -400.;
		FVector Normal = FVector::ZeroVector;
		double Pulse = 0.;
		bool bHard = false;
	};
	FColumn Cache[Columns * Columns];
	TWeakObjectPtr<const APlanetActor> LastBody;
	TWeakObjectPtr<UProceduralMeshComponent> Mesh;
	TWeakObjectPtr<UMaterialParameterCollection> Collection;
	TArray<FParticle> Particles;
	TArray<FVector> Points;
	TArray<FVector2D> UV, Payload;
	planet::precipitation::SurfaceWater Ground;
	planet::storm::Land Land;
	FSpaceGroundPressure Stems;
	double DullAt[11] = {}, Dull = 0.; // how dull the day is at places round the viewer, and taken together
	int32 DullNext = 0;
	FLinearColor LastWater = FLinearColor::Black, LastState = FLinearColor::Black, LastBlow = FLinearColor::Black;
	planet::Weather Air;
	FVector LastEye = FVector::ZeroVector;
	FVector Origin = FVector::ZeroVector;
	FVector Up = FVector::UpVector, East = FVector::RightVector, North = FVector::ForwardVector;
	FVector View = FVector::ForwardVector;
	planet::Vec3d EyeM;
	double Time = 0.;
	double Speed = 0.;
	// As much rain in flight as at rest. (-PriorStreaks: as before; -FlightStreaks=.6: that much of it at full speed.)
	const double Streaks = [] { float Told = FParse::Param(FCommandLine::Get(), TEXT("PriorStreaks")) ? 0.f : 1.f; FParse::Value(FCommandLine::Get(), TEXT("FlightStreaks="), Told); return FMath::Clamp(double(Told), 0., 1.5); }();
	double Stride = 0.; // how far the eye goes from one picture to the next, m
	FVector2D Ride = FVector2D::ZeroVector; // the eye among the gusts, m
	double Whole = 1.;     // how much of what hides the distance is drawn: the same at any speed (Gain, for the single drops, falls with it)
	double VeilDrawn = 0.; // what the veil of rain or snow really hides in this frame
	SpaceDaylight::EyeTravel Travel;
	FDelegateHandle Following;
	FVector Stands = FVector::ZeroVector, Glass = FVector::ZeroVector; // where the field was put down, and the veil's middle from there
	FVector Stepped = FVector::ZeroVector; // the eye's last step, m
	double Before = 0., ToldBehind = 0.;   // how far before the lens the veil really stood
	int32 VeilAt = -1;                     // its first corner
	double GridAge = 0.;
	double Floor = -400.;
	int32 Used = 0, Rendered = 0, Blocked = 0, Splashes = 0, Queries = 0;
	int32 LastUsed = 0;
	bool bHasGrid = false, bActive = false, bMissing = false, bSheltered = false, bRoof = false;

	// Blown sand: low veils that snake over the ground, and grains above them, thinning out with height.
	struct FBlown { FVector2D At = FVector2D::ZeroVector; double Height = 0., Size = 1., Seed = 0.; };
	static constexpr int32 Veils = 300, Grains = 520;
	TArray<FBlown> Blown;
	double Sandy = 0.;
	double Drifts = 0., AskDrifts = 0.; // loose snow underfoot, asked for once in a while
	double WhiteLand = 0., AskWhite = 0.;
	FVector WhiteAt = FVector::ZeroVector;

	// Dust devils: thin whirls that wander over hot open ground by day, when the wind is light.
	struct FDevil { FVector Foot = FVector::ZeroVector; double Age = 0., Life = 0., Tall = 0., Wide = 0., Seed = 0., Look = 0.; };
	TArray<FDevil> Devils;
	double Heat = 0.; // how much the air trembles
	bool bNoHaze = false;
	TWeakObjectPtr<UPostProcessComponent> Haze;
	TWeakObjectPtr<UMaterialInstanceDynamic> HazeLook;
	double Kind = 0.; // what blows: 0 sand, 10 snow (the styles of M_Precipitation)
	double Whirls = 0., NextDevil = 0.;

	// A downpour: beyond the single drops stand sheets of rain, many streaks to a sheet, in bands that the wind drives along; and
	// spray smokes off the ground.
	struct FSheet { planet::Vec3d At; double Seed = 0.; double Ground = 0.; bool bAsked = false; };
	static constexpr int32 SheetCount = 900, SprayCount = 260, CurtainCount = 26, ScudCount = 26;
	static constexpr double SheetReach = 62., SheetRise = 13., SprayReach = 26., CurtainReach = 420., ScudReach = 900.;
	TArray<FSheet> Sheets, Sprays, Curtains, Scuds;
	static constexpr int32 BankCount = 170, NearBanks = 70;
	TArray<FSheet> Banks; // of dust, in the thick of a storm
	int32 AskBank = 0;
	double Pour = 0.;            // 0 in ordinary rain, 1 in a downpour
	double Swept = 0.;           // how far the bands have been driven, m
	bool bKnowsPour = false;     // the material has the forms for it
	planet::Vec3d EarthNow{1.447, .940, .488}, EarthWant{1.447, .940, .488};
	double EarthAge = 0., EarthLow = 0., DustGust = .5;
	bool bKnowsVeil = false;     // and the one that takes away the sight
	TWeakObjectPtr<UMaterialInstanceDynamic> Paint;
	double WhereX = 0., WhereY = 0.; // the eye in the air that the wind carries along, m
	FVector2D Went = FVector2D::ZeroVector, Gone = FVector2D::ZeroVector; // how far the eye has gone, and the wind, m
	uint32 DevilsMade = 0;

	// (For comparison: all of it fades from 75 m/s on.)
	static bool PriorSpeed()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorRainSpeed"));
		return bPrior;
	}

	planet::Vec3d ToLocal(const FVector& V) const
	{
		return {V.Dot(East), V.Dot(North), V.Dot(Up)};
	}

	FVector FromLocal(const planet::Vec3d& P) const
	{
		return East * P.x + North * P.y + Up * P.z;
	}

	bool Create(UWorld& World)
	{
		if (Mesh.IsValid()) { return true; }
		if (bMissing) { return false; }
		UMaterialInterface* Look = LoadWeatherAsset<UMaterialInterface>(TEXT("M_Precipitation"));
		if (!Look || !Collection.IsValid())
		{
			UE_LOG(LogTemp, Display, TEXT("[Weather] Local precipitation material is unavailable"));
			bMissing = true;
			return false;
		}
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		AActor* Holder = World.SpawnActor<AActor>(Spawn);
		if (!Holder) { return false; }
		UProceduralMeshComponent* Field = NewObject<UProceduralMeshComponent>(Holder);
		Holder->SetRootComponent(Field);
		Field->SetMobility(EComponentMobility::Movable);
		Field->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Field->SetGenerateOverlapEvents(false);
		Field->SetCanEverAffectNavigation(false);
		Field->SetCastShadow(false);
		Field->bAffectDynamicIndirectLighting = false;
		Field->bAffectDistanceFieldLighting = false;
		UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Look, Field);
		Field->SetMaterial(0, Own);
		Paint = Own;
		Field->SetVisibility(false);
		Field->RegisterComponent();
		Mesh = Field;
		Points.SetNumZeroed(4*Quads);
		Payload.SetNumZeroed(4*Quads);
		UV.Reset(4*Quads);
		TArray<int32> Indices;
		Indices.Reserve(6*Quads);
		for (int32 I = 0; I < Quads; ++I)
		{
			const int32 A = I * 4;
			Indices.Append({A, A+1, A+2, A, A+2, A+3});
			UV.Append({FVector2D(0.,0.), FVector2D(1.,0.), FVector2D(1.,1.), FVector2D(0.,1.)});
		}
		Field->CreateMeshSection(0, Points, Indices, {}, UV, Payload, {}, {}, {}, {}, false);
		float Known = 0.f;
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorDownpour"));
		bKnowsPour = !bPrior && Look->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Sheets")), Known) && Known > .5f;
		FLinearColor Any;
		static const bool bNoVeil = FParse::Param(FCommandLine::Get(), TEXT("NoRainVeil"));
		bKnowsVeil = bKnowsPour && !bNoVeil && Look->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Zenith")), Any);
		Particles.Reset(3050);
		FWorldDelegates::OnWorldPostActorTick.Remove(Following); // (a new world makes a new mesh)
		Following = FWorldDelegates::OnWorldPostActorTick.AddLambda([this, Mine = TWeakObjectPtr<UWorld>(&World)](const UWorld* Of, ELevelTick, float) { if (Of == Mine.Get()) { Follow(*Of); } });
		for (uint32 I = 0; I < 3050; ++I) { Particles.Emplace(I); }
		return true;
	}

	// The camera moves after all this was laid out about its last place: from ten metres a second on, at seventeen pictures a second, the veil half a
	// metre before the eye stood behind the lens, and a storm in flight had lost its grey. In flight everything goes along with the camera. (On foot
	// splashes belong to the ground: there only the veil is put down one step ahead, see Shroud.)
	static bool PriorPlace()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorEyeOrder"));
		return bPrior;
	}

	void Follow(const UWorld& World)
	{
		const APlayerController* PC = World.GetFirstPlayerController();
		if (!bActive || !Mesh.IsValid() || !PC) { return; }
		FVector Eye;
		FRotator Turn;
		PC->GetPlayerViewPoint(Eye, Turn);
		const FVector Off = (Eye - Stands) * .01, Look = Turn.Vector();
		const bool bLeft = PriorPlace(), bGoes = !bLeft && SpaceRainSpeed::Goes(Speed, (Off - Stepped).Size());
		if (bGoes) { Mesh->SetWorldLocation(Eye); }
		// (After a cut the lens may look another way altogether, and the veil would stand at its back. And one laid a step ahead for a walk is too far off when all goes along.)
		if (!bLeft && VeilAt >= 0 && (Look.Dot(View) < .96 || (bGoes && !SpaceRainSpeed::Goes(Speed, 0.))))
		{
			FVector Across, Rise;
			Look.FindBestAxisVectors(Across, Rise);
			Glass = Look*SpaceRainSpeed::Sheet + (bGoes ? FVector::ZeroVector : Off);
			for (int32 I = 0; I < 4; ++I) { Points[VeilAt + I] = (Glass + Across*(I == 1 || I == 2 ? 3. : -3.) + Rise*(I > 1 ? 3. : -3.)) * 100.; }
			Mesh->UpdateMeshSection(0, Points, {}, UV, Payload, {}, {}, {}, {});
		}
		Before = (Glass - (bGoes ? FVector::ZeroVector : Off)).Dot(Look);
		if (VeilAt >= 0 && !SpaceRainSpeed::SheetStands(Before) && Time > ToldBehind)
		{
			ToldBehind = Time + 2.;
			UE_LOG(LogTemp, Warning, TEXT("[Weather] the veil stands %.2f m before the eye at %.0f m/s: it is not to be seen"), Before, Speed);
		}
	}

	void Quad(const FVector& At, const FVector& Across, const FVector& Along, double Style, double Opacity)
	{
		if (Used == Quads || Opacity < .007) { return; }
		const int32 I = 4 * Used++;
		Points[I] = (At - Across - Along) * 100.;
		Points[I+1] = (At + Across - Along) * 100.;
		Points[I+2] = (At + Across + Along) * 100.;
		Points[I+3] = (At - Across + Along) * 100.;
		for (int32 J = I; J < I+4; ++J) { Payload[J] = FVector2D(Style, FMath::Min(1., Opacity)); }
	}

	// In a downpour things go grey from a hundred and fifty metres and are gone at some hundreds, and sooner in a dust storm: a form over
	// the whole view, just before the eye, that knows the depth of every pixel (M_Precipitation, styles 80 to 82).
	enum class EVeil : uint8 { Rain, Dust, Snow };
	double Shroud(const EVeil What, const double SightM, const planet::Vec3d& Wind, const double Opacity, const double Low = 0., const double Flakes = 0.)
	{
		if (!bKnowsVeil || !Paint.IsValid() || Opacity < .01) { return 0.; }
		Paint->SetVectorParameterValue(TEXT("Zenith"), FLinearColor(FVector4f(FVector3f(Up), static_cast<float>(SightM))));
		// (-PriorSprayHeight: as before, the land gone from 28 metres up.)
		static const bool bPriorSpray = FParse::Param(FCommandLine::Get(), TEXT("PriorSprayHeight"));
		const double High = bPriorSpray ? FMath::Clamp(EyeM.z - Floor, 0., 200.)
			: SpaceRainSpeed::LayerHeight(EyeM.z - Floor, What == EVeil::Dust ? SpaceRainSpeed::SandM : What == EVeil::Snow ? SpaceRainSpeed::SnowM : SpaceRainSpeed::SprayM);
		static const bool bNoSpray = FParse::Param(FCommandLine::Get(), TEXT("NoLowSpray"));
		// (-PriorDustLevel: as before, a line across the dust at the height of the eye.)
		static const bool bPriorLevel = FParse::Param(FCommandLine::Get(), TEXT("PriorDustLevel"));
		Paint->SetVectorParameterValue(TEXT("Aloft"), FLinearColor(What == EVeil::Dust && !bPriorLevel ? 1.f : 0.f, 0.f, 0.f, 0.f));
		const bool bRain = What == EVeil::Rain;
		const bool bSnowing = What == EVeil::Snow;
		if (bSnowing) { Paint->SetVectorParameterValue(TEXT("Earth"), FLinearColor(static_cast<float>(Gone.X), static_cast<float>(Gone.Y), 0.f, static_cast<float>(Low))); }
		else if (bRain) { Paint->SetVectorParameterValue(TEXT("Earth"), FLinearColor(1.447f, .94f, .488f, bNoSpray ? 0.f : static_cast<float>(Low))); }
		Paint->SetVectorParameterValue(TEXT("Axis"), FLinearColor(FVector4f(FVector3f(East), static_cast<float>(Up.Cross(East).Dot(North) < 0. ? -1. - High : 1. + High))));
		// (Rain falls at some nine metres a second: at a height it is still upwind.)
		Paint->SetVectorParameterValue(TEXT("Where"), FLinearColor(static_cast<float>(bSnowing ? Went.X : WhereX), static_cast<float>(bSnowing ? Went.Y : WhereY),
			static_cast<float>(Wind.x * (bRain ? -.045 : bSnowing ? 1. : .001)), static_cast<float>(Wind.y * (bRain ? -.045 : bSnowing ? 1. : .001)))); // (dust: only which way; so little is nothing to an older material)
		// In flight the small gusts, new in every picture, give way to greater ones. (-PriorStormGusts: as before; -BroadGusts: in snowfall too.)
		static const bool bPriorGusts = FParse::Param(FCommandLine::Get(), TEXT("PriorStormGusts")), bInSnow = FParse::Param(FCommandLine::Get(), TEXT("BroadGusts"));
		const bool bRides = !bPriorGusts && (!bSnowing || bInSnow);
		Paint->SetScalarParameterValue(TEXT("Smear"), bRides ? static_cast<float>(FMath::Min(Stride, SpaceRainSpeed::GustStep)) : 0.f);
		Paint->SetVectorParameterValue(TEXT("Ride"), FLinearColor(static_cast<float>(Ride.X), static_cast<float>(Ride.Y), bRides ? 1.f : 0.f, 0.f));
		FVector Across, Rise;
		View.FindBestAxisVectors(Across, Rise);
		Glass = View*SpaceRainSpeed::Sheet + (PriorPlace() || SpaceRainSpeed::Goes(Speed, 0.) ? FVector::ZeroVector : Stepped);
		VeilAt = Used < Quads ? 4*Used : -1;
		Quad(Glass, Across*3., Rise*3., bRain ? 80. : What == EVeil::Dust ? 81. : 82. + .87*FMath::Clamp(Flakes, 0., 1.), Opacity);
		return Opacity;
	}

	FColumn& Column(const FIntPoint& Cell)
	{
		const int32 X = (Cell.X % Columns + Columns) % Columns;
		const int32 Y = (Cell.Y % Columns + Columns) % Columns;
		return Cache[Y*Columns + X];
	}

	static FIntPoint CellOf(const planet::Vec3d& P)
	{
		return {FMath::RoundToInt32(P.x / Step), FMath::RoundToInt32(P.y / Step)};
	}

	// Cache cells on the ground, not on the screen. The highest surface
	// intercepts the entire column below it, including decks and arcades.
	void Trace(UWorld& World, const FCollisionQueryParams& Query, const FIntPoint& Cell, FColumn& C)
	{
		const FVector XY = Origin + (East*Cell.X + North*Cell.Y)*(Step*100.);
		FHitResult Hit;
		const double CentreZ = EyeM.z * 100.;
		const bool bHit = World.LineTraceSingleByChannel(Hit, XY + Up*(CentreZ + 9200.),
			XY + Up*(CentreZ - 1800.), ECC_Visibility, Query);
		C.Cell = Cell;
		C.Expiry = Time + .68 + .23*planet::precipitation::unit(GetTypeHash(Cell));
		C.Top = bHit ? Up.Dot(Hit.ImpactPoint - Origin)*.01 : -400.;
		C.Normal = bHit ? Hit.ImpactNormal : FVector::ZeroVector;
		const AActor* Support = Hit.GetActor();
		C.bHard = Support && C.Normal.Dot(Up) > .38 && !Support->IsA<APlanetActor>() && !Support->IsA<APawn>();
		C.Pulse = planet::precipitation::unit(GetTypeHash(Cell) ^ 0x1ee293u);
		++Queries;
	}

	void Cover(UWorld& World, const APlanetActor& Body, const FVector& Eye, const AActor* Ignore, bool bReset, double Dt)
	{
		GridAge += Dt;
		if (bReset || GridAge > .16)
		{
			Floor = Up.Dot(Body.GroundUnder(Eye) - Origin)*.01;
			GridAge = 0.;
		}
		if (EyeM.z - Floor > 145. || Speed > 65.) { return; }
		FCollisionQueryParams Query(FName(TEXT("WeatherRoof")), true);
		if (Ignore) { Query.AddIgnoredActor(Ignore); }
		const FIntPoint At = CellOf(EyeM);
		const int32 Budget = bReset ? 65 : 18;
		// Visit closest cells first. Stagger expiry so still shots don't
		// continuously issue hundreds of traces or rebuild every tick.
		for (int32 D = 0; D <= Centre && Queries < Budget; ++D)
		{
			for (int32 X = -D; X <= D && Queries < Budget; ++X)
			{
				for (int32 Y = -D; Y <= D && Queries < Budget; Y += FMath::Abs(X)==D ? 1 : D*2)
				{
					const FIntPoint Cell(At.X+X, At.Y+Y);
					FColumn& C = Column(Cell);
					if (C.Cell != Cell || C.Expiry <= Time) { Trace(World, Query, Cell, C); }
				}
			}
		}
	}

	#include "SpaceRainSurface.inl"

	void Impact(const FColumn& C, double Brightness, const uint32 Which = 0)
	{
		// A thin ring only on a traced, upward-facing surface. Vary its
		// centre and period on every impact without advancing a shared RNG.
		if (C.Top < EyeM.z - 9. || C.Top > EyeM.z + 3. || C.Normal.Dot(Up) < .78 ||
			C.Expiry < Time || Used >= Quads) { return; }
		const double Cycle = Time*(1.33 + C.Pulse*1.24)*(1. + .8*Pour) + C.Pulse*2. + Which*.37;
		const double Age = FMath::Frac(Cycle) * 2.64;
		if (Age >= 1.) { return; }
		const uint32 Seed = GetTypeHash(C.Cell) ^ (static_cast<uint32>(Cycle)*0x7535a73u) ^ (Which*0x51e7u);
		FVector A, B;
		C.Normal.FindBestAxisVectors(A, B);
		const FVector Contact = FromLocal(planet::Vec3d(C.Cell.X*Step, C.Cell.Y*Step, C.Top) - EyeM)
			+ C.Normal*.011 + (A*(planet::precipitation::unit(Seed)-.5) + B*(planet::precipitation::unit(Seed+1)-.5)) * (Which ? Step : 1.);
		const double Away = Contact.Size();
		if (Away > (Which ? 14. : 9.) || View.Dot(Contact) < 0.) { return; }
		const double R = .012 + .096*Age;
		const int32 Before = Used;
		if (Away < 8.) { Quad(Contact, A*R, B*R, 2., (.56 - .53*Age)*Brightness); }
		if (Pour > .2 && Age < .45)
		{
			// The drop bursts as it lands: a crown of a few centimetres, gone at once.
			const double High = (.012 + .016*planet::precipitation::unit(Seed+2)) * (1. + .05*Away);
			const FVector Aside = Contact.GetSafeNormal().Cross(Up).GetSafeNormal();
			Quad(Contact + C.Normal*High, Aside*High*1.5, Up*High, 20. + (Seed >> 4 & 7u) + Age, .8*Pour*(1. - 2.*Age)*Brightness);
		}
		Splashes += Used - Before;
	}

	// How thick the rain falls at a place just now: bands some thirty metres apart, bent and broken, run before the wind.
	double Band(const planet::Vec3d& P, const planet::Vec3d& Wind) const
	{
		const planet::Vec3d G = P + EyeM;
		const double Mps = FMath::Max(.5, FMath::Sqrt(Wind.x*Wind.x + Wind.y*Wind.y));
		const double Along = (G.x*Wind.x + G.y*Wind.y) / Mps - Swept, Side = (G.x*Wind.y - G.y*Wind.x) / Mps;
		const double Wave = FMath::Sin(Along*.19 + 1.7*FMath::Sin(Side*.083 + Along*.021)) + .6*FMath::Sin(Along*.071 - Side*.117 + 2.);
		return FMath::Lerp(1., FMath::SmoothStep(-1.05, .95, Wave), .85);
	}

	void Downpour(const FVector& MoveMps, const planet::Vec3d& Shift, const planet::Vec3d& Wind, const double Dt, const double Gain)
	{
		using planet::precipitation::unit;
		using planet::precipitation::wrap;
		using planet::smoothstep; // (Unreal's own gives 0 when the edges fall)
		if (Sheets.IsEmpty())
		{
			auto Fill = [](TArray<FSheet>& Of, const int32 Count, const double Reach, const uint32 Salt)
			{
				for (int32 I = 0; I < Count; ++I)
				{
					auto U = [&](const uint32 Id) { return unit(Salt + static_cast<uint32>(I)*7u + Id); };
					Of.Add({{(2.*U(0)-1.)*Reach, (2.*U(1)-1.)*Reach, (2.*U(2)-1.)*SheetRise}, U(3)});
				}
			};
			Fill(Sheets, SheetCount, SheetReach, 0x6a11u);
			Fill(Sprays, SprayCount, SprayReach, 0x2f07u);
			Fill(Curtains, CurtainCount, CurtainReach, 0x7c35u);
			Fill(Scuds, ScudCount, ScudReach, 0x4d19u);
		}
		const double Mps = FMath::Sqrt(Wind.x*Wind.x + Wind.y*Wind.y);
		Swept = FMath::Fmod(Swept + Mps*.8*Dt, 200000.);
		// Furthest first: whole curtains of rain with gaps between them, as high as the haze lets one see, leaning with the wind.
		const FVector Blow = FromLocal(planet::Vec3d(Wind.x, Wind.y, 0.));
		static const bool bNoSheets = FParse::Param(FCommandLine::Get(), TEXT("NoRainSheets")), bNoSpray = FParse::Param(FCommandLine::Get(), TEXT("NoRainSpray")),
			bNoScud = FParse::Param(FCommandLine::Get(), TEXT("NoScud"));
		// Rags of cloud torn off the base, low overhead: they give the grey a ceiling that moves.
		for (FSheet& S : Scuds)
		{
			S.At = S.At + planet::Vec3d(Wind.x, Wind.y, 0.)*(1.5*Dt) - Shift;
			S.At.x = wrap(S.At.x, ScudReach); S.At.y = wrap(S.At.y, ScudReach);
			const double High = Floor - EyeM.z + 130. + 240.*(.5 + .5*FMath::Sin(17.*S.Seed));
			if (bNoScud || High < 60.) { continue; }
			const FVector At = FromLocal(planet::Vec3d(S.At.x, S.At.y, High));
			const double Range = At.Size();
			if (At.Dot(View) < Range*.1) { continue; }
			const FVector Sight = At / Range, Across = Sight.Cross(Up).GetSafeNormal();
			Quad(At, Across*(150. + 130.*S.Seed + .16*Range), Across.Cross(Sight)*(38. + 34.*S.Seed + .05*Range), 60. + .98*S.Seed,
				.8*Pour*Pour*smoothstep(ScudReach, 480., Range)*smoothstep(.12, .34, High/Range)*Whole);
		}
		// (-RainSight=150: as before.)
		static const double Sight = [] { float Told = SpaceRainSpeed::Downpour; FParse::Value(FCommandLine::Get(), TEXT("RainSight="), Told); return FMath::Clamp(double(Told), 50., 1100.); }();
		VeilDrawn = Shroud(EVeil::Rain, SpaceRainSpeed::SightM(Pour, Sight), Wind, SpaceRainSpeed::Veil(Pour, Whole, EyeM.z - Floor), Pour * (.45 + 1.1*FMath::Clamp(Air.gust, 0., 1.)));
		if (bNoSheets) { return; }
		if (!bKnowsVeil) for (FSheet& S : Curtains)
		{
			S.At = S.At + planet::Vec3d(Wind.x, Wind.y, 0.)*(.8*Dt) - Shift;
			S.At.x = wrap(S.At.x, CurtainReach); S.At.y = wrap(S.At.y, CurtainReach);
			const double Range = FMath::Sqrt(S.At.x*S.At.x + S.At.y*S.At.y);
			if (Range < 60. || EyeM.z - Floor > 300.) { continue; }
			const double High = 34. + .30*Range;
			const FVector At = FromLocal(planet::Vec3d(S.At.x, S.At.y, Floor - EyeM.z + High - 3.));
			if (At.Dot(View) < Range*.2) { continue; }
			const FVector Across = (At/Range).Cross(Up).GetSafeNormal();
			Quad(At, Across*(30. + .20*Range), Up*High - Blow*(.024*High), 50. + .98*S.Seed,
				.5*Pour*smoothstep(60., 120., Range)*smoothstep(CurtainReach, CurtainReach*.7, Range)*Whole);
		}
		for (FSheet& S : Sheets)
		{
			const planet::Vec3d Fall(Wind.x*.38, Wind.y*.38, -8.6 - 1.4*S.Seed);
			S.At = S.At + Fall*Dt - Shift;
			S.At.x = wrap(S.At.x, SheetReach); S.At.y = wrap(S.At.y, SheetReach); S.At.z = wrap(S.At.z, SheetRise);
			const FVector At = FromLocal(S.At);
			const double Range = At.Size();
			if (Range < 2.5 || At.Dot(View) < Range*.2) { continue; }
			const FVector Sight = At / Range;
			FVector Way = FromLocal(Fall) - MoveMps;
			const double Rush = Way.Size();
			Way -= Sight * Sight.Dot(Way);
			const double Lines = Streaks > 0. ? SpaceRainSpeed::Lines(MoveMps.Size(), Way.Size() / FMath::Max(Rush, .1)) : 1.;
			Way = Way.GetSafeNormal();
			if (Way.IsNearlyZero()) { continue; }
			const FVector Across = Sight.Cross(Way).GetSafeNormal();
			const double Edge = smoothstep(2.5, 5., Range) * smoothstep(SheetReach, SheetReach*.72, Range)
				* smoothstep(SheetRise, SheetRise*.6, FMath::Abs(S.At.z)) * (bSheltered ? smoothstep(6., 11., Range) : 1.);
			Quad(At, Across*(1.5 + .085*Range), Way*(Lines*(1.9 + .075*Range)), 30. + .98*S.Seed, .80*Pour*Edge*Band(S.At, Wind)*Gain);
		}
		if (bNoSpray || Speed > 14. || bSheltered || EyeM.z - Floor > 30.) { return; }
		for (FSheet& S : Sprays)
		{
			// Low smoke of burst drops: up with a gust, gone after some metres.
			S.At = S.At + planet::Vec3d(Wind.x, Wind.y, 0.)*(.34*Dt) - Shift;
			S.At.x = wrap(S.At.x, SprayReach); S.At.y = wrap(S.At.y, SprayReach);
			const FColumn& C = Column(CellOf(S.At + EyeM));
			const double Top = C.Cell == CellOf(S.At + EyeM) && C.Top > -399. ? C.Top : Floor;
			const FVector At = FromLocal(planet::Vec3d(S.At.x, S.At.y, Top + .10 + .16*S.Seed - EyeM.z));
			const double Range = At.Size();
			if (Range < 1.6 || At.Dot(View) < 0.) { continue; }
			const FVector Across = (At/Range).Cross(Up).GetSafeNormal();
			const double Flat = smoothstep(SprayReach, SprayReach*.6, FMath::Sqrt(S.At.x*S.At.x + S.At.y*S.At.y));
			const double Pulse = .5 + .5*FMath::Sin(Time*(.9 + 1.3*S.Seed) + 40.*S.Seed);
			Quad(At, Across*(1.3 + 1.8*S.Seed), Up*(.18 + .22*S.Seed), 40. + .98*S.Seed,
				.80*Pour*Flat*Pulse*smoothstep(1.6, 3.2, Range)*Band(S.At, Wind)*smoothstep(3., 14., Mps)*Gain);
		}
	}

	void Draw(const FParticle& P, const FVector& MoveMps, const FVector& Wind, double Gain)
	{
		const double Weight = P.opacity(Air.shower, Air.snowFraction);
		if (Weight < .015 || Used >= Quads) { return; }
		const FVector At = FromLocal(P.position);
		if (At.Dot(View) < -.18) { return; }
		const double Range = At.Size();
		const bool bSnow = P.snow(Air.snowFraction);
		const double Shell = bSheltered ? FMath::SmoothStep(3.7, 6.6, Range) : 1.;
		const auto Loc = P.position + EyeM;
		const FIntPoint Cell = CellOf(Loc);
		const FColumn& C = Column(Cell);
		const bool bSampled = C.Cell == Cell && C.Expiry + .33 > Time;
		const double Top = bSampled && C.Top > -399. ? C.Top : Floor;
		const double Gap = Loc.z - Top;
		if (Shell <= .01 || Gap < .025 || (!bSampled && bSheltered && Speed < 12.))
		{
			++Blocked;
			return;
		}
		const double Soft = FMath::SmoothStep(.025, .31, Gap) * Shell * Gain;
		const FVector Sight = At / Range;
		// Wind-projected rain needs a shorter shutter and lower per-pixel
		// energy for long trails. Flakes too: drawn out by the wind at full strength they were hard white lozenges, brighter than the snow
		// on the ground. (-PriorFlakes: as they were.)
		static const bool bOldFlakes = FParse::Param(FCommandLine::Get(), TEXT("PriorFlakes"));
		const bool bSoftFlake = bSnow && !bOldFlakes;
		const double Exposure = bSoftFlake ? .010 : bSnow ? .017 : .0114 + .020*Pour;
		FVector Velocity = FromLocal(P.velocity) - MoveMps;
		Velocity -= Sight * Sight.Dot(Velocity);
		const double Streak = Velocity.Size() * .5 * Exposure;
		const double AngularWidth = (bSnow ? .00084 : .00068) * Range;
		const double Width = P.scale * (bSoftFlake ? .0072 : bSnow ? .0105 : .0023) + AngularWidth;
		const double Slowest = bSnow ? .32 : .67 + .3*Pour, Longest = PriorSpeed() ? Slowest : SpaceRainSpeed::Trail(Slowest, MoveMps.Size());
		const double Trail = FMath::Clamp(Streak, Width, Longest);
		const FVector Axis = Streak > .0001 ? Velocity.GetSafeNormal() : Wind;
		FVector Across = Sight.Cross(Axis).GetSafeNormal();
		if (Across.IsNearlyZero()) { Across = FVector::ForwardVector; }
		const FVector Along = Across.Cross(Sight);
		const double Glint = bSnow ? .76 + .22*FMath::Sin(Time*6.7 + P.phase)
			: (.69 + .26*FMath::Sin(Time*4.34 + P.phase)) * (.64 + .36/(1. + 7.*Trail));
		const double Sharp = bSnow ? (.47 + .14*P.speed) : (.155 + .115*P.speed) * (1. + 2.4*Pour);
		const double Fade = SpaceRainSpeed::Thinned(Slowest, Trail, Streaks > 0. && !bSnow ? .35 : .8) * Sharp * Glint * Weight * Soft * FMath::Clamp(1.42 - .047*Range, .43, 1.)
			* (bSoftFlake ? FMath::Pow(Width / Trail, .75) * FMath::Lerp(.25, .85, FMath::SmoothStep(.7, 2.4, Range)) : 1.); // (and one right before the eye is out of focus)
		Quad(At, Across*Width, Along*Trail, bSnow ? 1. : 0., Fade);
	}

	// How much of the daylight the clouds take away over some twenty kilometres round the viewer: 0 under an open sky, 1 under a storm. The sea turns grey by
	// it (SurfaceState.w). One place is asked in each frame, for the map is slow to change; high above the clouds it means nothing and fades out.
	void Overcast(const UWorld& World, const APlanetActor* Body, const FVector& Eye, const double Dt, const bool bReset)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorOvercast"));
		if (bOff || !Body || Body->Visual().Archetype == EPlanetArchetype::Desert || !SpaceCloudscape::On()) { Dull = 0.; return; }
		const planet::WeatherClimate Region = Body->Climate();
		const planet::Vec3d P = Body->ToPlanetM(Eye), Over = planet::normalized(P);
		const planet::Vec3d East = planet::normalized(planet::cross(FMath::Abs(Over.z) > .95 ? planet::Vec3d(1., 0., 0.) : planet::Vec3d(0., 0., 1.), Over)), North = planet::cross(Over, East);
		constexpr int32 Places = UE_ARRAY_COUNT(DullAt);
		const auto Ask = [&](const int32 I)
		{
			const int32 Ring = I == 0 ? 0 : I < 5 ? 4 : 6;
			const double Turn = Ring == 0 ? 0. : UE_DOUBLE_TWO_PI * (I - (Ring == 4 ? 1 : 5) + .25) / Ring, AwayM = Ring == 0 ? 0. : Ring == 4 ? 5000. : 12000.;
			const planet::Vec3d At = planet::normalized(Over + (East * FMath::Cos(Turn) + North * FMath::Sin(Turn)) * (AwayM / Region.radiusM)) * (Region.radiusM + 20.);
			const planet::Weather There = planet::weatherAt(Region, At, SpaceCloudscape::Clock(&World));
			DullAt[I] = FMath::SmoothStep(.42, .72, There.cloud) * FMath::Lerp(.45, 1., FMath::SmoothStep(.2, .6, There.lift)); // (a flat deck lets half of it through)
		};
		if (bReset) { for (int32 I = 0; I < Places; ++I) { Ask(I); } }
		else { DullNext = (DullNext + 1) % Places; Ask(DullNext); }
		double Sum = 0., Weight = 0.;
		for (int32 I = 0; I < Places; ++I) { const double W = I == 0 ? 2. : I < 5 ? 1. : .6; Sum += W * DullAt[I]; Weight += W; }
		const double Want = Sum / Weight * (1. - FMath::SmoothStep(1700., 4500., planet::length(P) - Region.radiusM));
		Dull = bReset ? Want : FMath::Lerp(Want, Dull, FMath::Exp(-Dt / 3.));
	}

	void Wet(UWorld& World, double Day, double Dt, bool bReset, const bool bDusty)
	{
		Dt *= SpaceCloudscape::Pace();
		Ground.advance(Air, Day, Dt, bReset);
		Land.advance(Air, Day, Dt, bReset);
		if (bMissing) { return; }
		if (!Collection.IsValid())
		{
			Collection = LoadWeatherAsset<UMaterialParameterCollection>(TEXT("MPC_Precipitation"));
			if (!Collection.IsValid())
			{
				bMissing = true;
				UE_LOG(LogTemp, Display, TEXT("[Weather] Surface water assets absent"));
			}
		}
		if (Collection.IsValid())
		{
			const FLinearColor Water(static_cast<float>(Ground.film), static_cast<float>(Ground.frost),
				static_cast<float>(Day), static_cast<float>(Air.shower));
			if (!LastWater.Equals(Water, .004f) || bReset || (Ground.film + Ground.frost < .002 && LastWater.R + LastWater.G > .002f))
			{
				if (auto* Values = World.GetParameterCollectionInstance(Collection.Get()))
				{
					Values->SetVectorParameterValue(TEXT("SurfaceWater"), Water);
					LastWater = Water;
				}
			}
			// For plants, puddles and dust: what lies on the land, and the wind with its gusts.
			const FVector Wind = PlanetUnreal::Direction(Air.windMps);
			const FLinearColor State(static_cast<float>(Land.puddle), static_cast<float>(Land.dust * (bDusty ? 1. : .15)), // (a green world has little dust to lose)
				 static_cast<float>(SpaceDaylight::UnderStorm(Air.shower * (1. - Air.snowFraction))), static_cast<float>(Dull));
			const FLinearColor Blow(static_cast<float>(Wind.X), static_cast<float>(Wind.Y), static_cast<float>(Wind.Z), static_cast<float>(Air.gust));
			if (!LastState.Equals(State, .004f) || !LastBlow.Equals(Blow, .02f) || bReset)
			{
				if (auto* Values = World.GetParameterCollectionInstance(Collection.Get()))
				{
					Values->SetVectorParameterValue(TEXT("SurfaceState"), State);
					Values->SetVectorParameterValue(TEXT("SurfaceWind"), Blow);
					LastState = State; LastBlow = Blow;
				}
			}
		}
	}

	// How much sand is up: it starts to creep at some seven metres a second, and a dust storm brings its own.
	static double SandOf(const planet::Weather& Air, const APlanetActor* Body)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorSand"));
		if (bOff || !Body || Body->Visual().Archetype != EPlanetArchetype::Desert) { return 0.; }
		return FMath::Clamp(.75 * FMath::SmoothStep(6.5, 17., planet::length(Air.windMps)) + Air.dust, 0., 1.);
	}

	// Snow is lighter than sand: it runs along the ground from some five metres a second, and smokes off the ridges in a storm.
	double SnowOf(const APlanetActor* Body, const FVector& Eye, const double Dt, const bool bArrival)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorSand"));
		if (bOff || !Body || Body->Visual().Archetype == EPlanetArchetype::Desert) { return 0.; }
		AskDrifts -= Dt;
		if (bArrival || AskDrifts <= 0.)
		{
			AskDrifts = 1.5;
			const planet::Vec3d P = Body->ToPlanetM(Eye), D = planet::normalized(P);
			const double GroundM = Body->Terrain().heightAt(D), Above = planet::length(P) - Body->Terrain().radiusM() - GroundM;
			Drifts = Above > 60. ? 0. : planet::snowCoverAt(Body->Terrain(), D, GroundM, 8., Body->Terrain().climateAt(D, GroundM));
		}
		// Wet snow lies still.
		return FMath::Max(Drifts, FMath::Min(1., Ground.frost)) * (1. - FMath::Min(1., Ground.film)) * FMath::SmoothStep(4.5, 13., planet::length(Air.windMps));
	}

	// How white the land under the viewer is, at any speed and height (Drifts knows only what lies underfoot).
	double White(const APlanetActor* Body, const FVector& Eye, const double Dt)
	{
		if (!Body || Body->Visual().Archetype == EPlanetArchetype::Desert) { AskWhite = 0.; return WhiteLand = 0.; }
		if ((AskWhite -= Dt) <= 0. || FVector::DistSquared(Eye, WhiteAt) > FMath::Square(100000.)) // (or after a jump)
		{
			AskWhite = 1.; WhiteAt = Eye;
			const planet::Vec3d D = planet::normalized(Body->ToPlanetM(Eye));
			const double GroundM = Body->Terrain().heightAt(D);
			WhiteLand = planet::snowCoverAt(Body->Terrain(), D, GroundM, 8., Body->Terrain().climateAt(D, GroundM));
		}
		return FMath::Clamp(FMath::Max(WhiteLand, Ground.frost), 0., 1.) * (1. - FMath::Clamp(Ground.film, 0., 1.));
	}

	static double WhirlsOf(const planet::Weather& Air, const APlanetActor* Body, const double Sunlight)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorSand"));
		if (bOff || !Body || Body->Visual().Archetype != EPlanetArchetype::Desert) { return 0.; }
		const double Mps = planet::length(Air.windMps);
		return FMath::SmoothStep(.35, .6, Sunlight) * planet::smoothstep(12., 8., Mps) * planet::smoothstep(.12, .03, Air.dust);
	}

	void Whirl(const APlanetActor& Body, const FVector& Eye, const planet::Vec3d& Wind, const double Dt, const double Gain)
	{
		const FVector Blow = FromLocal(planet::Vec3d(Wind.x, Wind.y, 0.));
		NextDevil -= Dt;
		if (KnowsSand() && Whirls > .3 && Devils.Num() < 2 && NextDevil <= 0.)
		{
			auto U = [this](const uint32 Id) { return planet::precipitation::unit(0x5b21u + DevilsMade * 13u + Id); };
			FDevil D;
			// More of them ahead than behind, where nobody looks.
			const double Away = 300. + 1300. * U(0), Turn = 2. * UE_DOUBLE_PI * U(1);
			const FVector Ahead = FVector::VectorPlaneProject(View, Up).GetSafeNormal();
			const FVector Way = ((East * FMath::Cos(Turn) + North * FMath::Sin(Turn)) + Ahead * .6).GetSafeNormal();
			D.Foot = Body.GroundUnder(Eye + Way * (Away * 100.));
			D.Life = 70. + 190. * U(2); D.Tall = 60. + 260. * U(3) * U(3); D.Seed = U(5);
			// The tall ones are stout as well: of one width for all, a whirl of 300 m was a red hair.
			static const bool bHair = FParse::Param(FCommandLine::Get(), TEXT("PriorDevilWidth"));
			D.Wide = bHair ? 2.2 + 4.5 * U(4) : 1.5 + D.Tall * (.034 + .022 * U(4));
			Devils.Add(D);
			++DevilsMade;
			NextDevil = 50. + 150. * U(6);
		}
		for (int32 I = Devils.Num() - 1; I >= 0; --I)
		{
			FDevil& D = Devils[I];
			D.Age += Dt; D.Look -= Dt;
			D.Foot += (Blow * .75 + (East * FMath::Sin(D.Age * .21 + 9. * D.Seed) + North * FMath::Cos(D.Age * .17 + 5. * D.Seed)) * 1.6) * (Dt * 100.);
			if (D.Look <= 0.) { D.Foot = Body.GroundUnder(D.Foot); D.Look = .35; }
			const FVector Foot = (D.Foot - Eye) * .01;
			const double Range = Foot.Size();
			if (D.Age > D.Life || Range > 2600.) { Devils.RemoveAtSwap(I); continue; }
			const double Alive = FMath::SmoothStep(0., 14., D.Age) * planet::smoothstep(D.Life, D.Life - 20., D.Age) * FMath::SmoothStep(.0, .3, Whirls)
				* FMath::SmoothStep(25., 70., Range) * planet::smoothstep(2600., 1700., Range);
			if (Alive < .02 || Foot.Dot(View) < -40.) { continue; }
			static const bool bPillar = FParse::Param(FCommandLine::Get(), TEXT("PriorDevil"));
			if (!bPillar) { Rope(D, Foot, Blow, Alive * Gain); continue; }
			constexpr int32 Puffs = 60;
			for (int32 K = 0; K < Puffs; ++K)
			{
				// Climbing round and round; the foot is a skirt of coarse sand, the top fades into the air.
				const double Own = planet::precipitation::unit(0x91u + K * 7u), Climb = FMath::Frac((K + .5) / Puffs + D.Age * (.010 + .006 * D.Seed));
				const double H = FMath::Pow(Climb, 1.35), High = D.Tall * H * (.4 + .6 * FMath::SmoothStep(0., 22., D.Age));
				const double Radius = D.Wide * (.55 + 1.7 * H + .9 * FMath::Exp(-H * 26.));
				const double Angle = Own * 2. * UE_DOUBLE_PI - D.Age * (5.2 / (1. + 3. * H));
				const double Sway = High * .07 * FMath::Sin(D.Age * .5 + H * 4. + 6. * D.Seed);
				const FVector At = Foot + Up * (High + Radius * .35) + Blow * (High * .030) + East * (Radius * .75 * FMath::Cos(Angle) + Sway) + North * (Radius * .75 * FMath::Sin(Angle));
				const FVector To = At.GetSafeNormal();
				const FVector Across = FVector::CrossProduct(Up, To).GetSafeNormal(), Rise = FVector::CrossProduct(To, Across).GetSafeNormal();
				const double Size = Radius * (1.15 + .5 * Own) + High * .012;
				const double Dense = (.10 + .34 * FMath::Exp(-H * 9.)) * planet::smoothstep(1., .55, Climb) * FMath::SmoothStep(0., .02, Climb);
				Quad(At, Across * Size, Rise * (Size * 1.25), 6. + .98 * Own, Dense * Alive * Gain);
			}
		}
	}

	// A slim rope that leans down the wind and bends slowly, torn here and there, wider and paler aloft; round its foot a low skirt of coarse
	// sand, darker than the rest. The far half of it is drawn first.
	void Rope(const FDevil& D, const FVector& Foot, const FVector& Blow, const double Gain)
	{
		using planet::smoothstep;
		constexpr int32 Puffs = 150;
		const double Tall = D.Tall * (.4 + .6 * FMath::SmoothStep(0., 22., D.Age));
		const FVector Lee = Blow.GetSafeNormal(UE_SMALL_NUMBER, East), Beside = FVector::CrossProduct(Up, Lee), To = Foot.GetSafeNormal();
		const FVector Across = FVector::CrossProduct(Up, To).GetSafeNormal(), Rise = FVector::CrossProduct(To, Across).GetSafeNormal();
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			for (int32 K = 0; K < Puffs; ++K)
			{
				const double Own = planet::precipitation::unit(0x91u + K * 7u), Climb = FMath::Frac((K + .5) / Puffs + D.Age * (.012 + .006 * D.Seed));
				const bool bSkirt = K % 6 == 0;
				const double H = bSkirt ? .10 * FMath::Pow(Climb, 1.6) : FMath::Pow(Climb, 1.25), Angle = Own * 2. * UE_DOUBLE_PI - D.Age * (6.5 / (1. + 2.2 * H));
				const FVector Out = Lee * FMath::Cos(Angle) + Beside * FMath::Sin(Angle);
				if ((Out.Dot(To) > 0.) != (Pass == 0)) { continue; }
				const double High = Tall * H, Free = smoothstep(0., .25, H);
				const double Lean = High * (.10 + .16 * H) + Tall * (.055 * FMath::Sin(H * 5.1 + D.Age * .23 + 6. * D.Seed) + .022 * FMath::Sin(H * 11.7 - D.Age * .41 + 9. * D.Seed)) * Free;
				const double Sway = Tall * (.045 * FMath::Sin(H * 4.3 - D.Age * .19 + 4. * D.Seed) + .018 * FMath::Sin(H * 12.9 + D.Age * .37 + 2. * D.Seed)) * Free;
				double Radius, Size, Tallness, Dense;
				if (bSkirt)
				{
					Radius = D.Wide * (1.1 + 3.4 * Climb); Size = D.Wide * (.8 + Own) * (.7 + .9 * Climb); Tallness = .8;
					Dense = .34 * smoothstep(1., .3, Climb) * smoothstep(0., .1, Climb);
				}
				else
				{
					const double Torn = smoothstep(.25, .75, .5 + .32 * FMath::Sin(H * 17. - D.Age * .6 + 7. * D.Seed) + .25 * FMath::Sin(H * 41. + D.Age * .35 + 3. * Own));
					Radius = D.Wide * (.55 + .4 * H + 1.3 * H * H * H); Size = Radius * (.62 + .75 * Own) + High * .010; Tallness = 1.55;
					Dense = (.18 + .36 * FMath::Exp(-H * 4.5)) * (.5 + .7 * Torn) * smoothstep(1., .38, Climb) * smoothstep(0., .02, Climb);
				}
				const FVector At = Foot + Up * (High + Size * .4) + Lee * Lean + Beside * Sway + Out * (Radius * .72);
				const double Tilt = -.35 * FMath::Cos(Angle + .8), C = FMath::Cos(Tilt), S = FMath::Sin(Tilt);
				Quad(At, (Across * C + Rise * S) * Size, (Rise * C - Across * S) * (Size * Tallness), (bSkirt || Own > .3 + 4. * H ? 7. : 6.) + .98 * Own, Dense * Gain);
			}
		}
	}

	// An older M_Precipitation knows no sand and drew every grain and veil as a splash ring. M_HeatHaze is made by the same script, after the sand: if it is there, so is the sand.
	static bool KnowsSand()
	{
		static const bool bKnown = FPackageName::DoesPackageExist(TEXT("/Game/Planet/Weather/M_HeatHaze"));
		return bKnown;
	}

	// In the thick of a dust storm one sees no further than some hundred metres: banks of dust run over the ground, one behind the other.
	void Smother(const APlanetActor& Body, const FVector& Eye, const planet::Vec3d& Shift, const planet::Vec3d& Wind, const double Dt, const double Gain)
	{
		using planet::smoothstep;
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("NoDustBanks"));
		const double Thick = bOff || !bKnowsPour || bSheltered || Body.Visual().Archetype != EPlanetArchetype::Desert ? 0. : smoothstep(.2, .8, Air.dust);
		if (Thick < .01) { Banks.Reset(); return; }
		if (bKnowsVeil)
		{
			// It comes in gusts: now one sees a hundred and fifty metres, now a stone's throw.
			static const bool bEven = FParse::Param(FCommandLine::Get(), TEXT("PriorDustFoot"));
			DustGust = FMath::Lerp(FMath::Clamp(Air.gust, 0., 1.), DustGust, FMath::Exp(-Dt * 1.1));
			const double Sight = bEven ? 34. : 32. * FMath::Lerp(1.6, .5, FMath::SmoothStep(.2, .85, DustGust));
			Shroud(EVeil::Dust, FMath::Lerp(420., Sight, Thick), Wind, FMath::SmoothStep(0., .35, Thick)*Whole);
			return;
		}
		if (Banks.IsEmpty())
		{
			for (int32 I = 0; I < BankCount; ++I)
			{
				auto U = [I](const uint32 Id) { return planet::precipitation::unit(0x3a57u + static_cast<uint32>(I)*7u + Id); };
				const double R = I < BankCount - NearBanks ? 250. : 60.;
				Banks.Add({{(2.*U(0)-1.)*R, (2.*U(1)-1.)*R, 0.}, U(3)});
			}
		}
		// The lie of the land under each, a few at a time.
		const planet::Vec3d EyeP = Body.ToPlanetM(Eye);
		const double EyeR = planet::length(EyeP);
		auto Ask = [&](FSheet& S)
		{
			const planet::Vec3d D = planet::normalized(Body.ToPlanetM(Eye + FromLocal(S.At)*100.));
			S.Ground = Body.Terrain().radiusM() + Body.Terrain().heightAt(D) - EyeR;
			S.bAsked = true;
		};
		for (int32 K = 0; K < 8; ++K) { AskBank = (AskBank + 1) % Banks.Num(); Ask(Banks[AskBank]); }
		for (int32 I = 0; I < Banks.Num(); ++I)
		{
			FSheet& S = Banks[I];
			const double R = I < BankCount - NearBanks ? 250. : 60.;
			S.At = S.At + planet::Vec3d(Wind.x, Wind.y, 0.)*((.55 + .3*S.Seed)*Dt) - planet::Vec3d(Shift.x, Shift.y, 0.);
			const planet::Vec3d Was = S.At;
			S.At.x = planet::precipitation::wrap(S.At.x, R); S.At.y = planet::precipitation::wrap(S.At.y, R);
			if (!S.bAsked || FMath::Abs(Was.x - S.At.x) + FMath::Abs(Was.y - S.At.y) > 1.) { Ask(S); }
			const double Range = FMath::Sqrt(S.At.x*S.At.x + S.At.y*S.At.y), High = 1.6 + .11*Range*(.6 + .8*S.Seed);
			const FVector At = FromLocal(planet::Vec3d(S.At.x, S.At.y, S.Ground + High*.55));
			if (Range < 5. || At.Dot(View) < Range*.1) { continue; }
			const FVector Across = (At/Range).Cross(Up).GetSafeNormal();
			Quad(At, Across*((7. + .42*Range)*(.8 + .5*S.Seed)), Up*High, 70. + .98*S.Seed,
				.75*Thick*smoothstep(5., 12., Range)*smoothstep(R*(R > 100. ? 1. : 1.3), R*.8, Range)*Whole);
		}
	}

	// Dust and sand have the colour of the land they were lifted from: the ground here and upwind, as the land itself is painted.
	void Earthen(const APlanetActor* Body, const FVector& Eye, const planet::Vec3d& Wind, const double Dt, const bool bArrival)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorDustColour"));
		if (bOff || !Body || !Paint.IsValid() || (Sandy < .01 && Air.dust < .15)) { EarthAge = 0.; return; }
		if (bArrival) { EarthAge = 0.; }
		const bool bFirst = EarthAge <= 0.;
		if ((EarthAge -= Dt) <= 0.)
		{
			EarthAge = .7;
			const planet::Vec3d Way = Wind * (1. / FMath::Max(.5, planet::length(Wind)));
			planet::Vec3d Sum;
			for (const double Back : {0., 60., 200., 500.})
			{
				const planet::Vec3d D = planet::normalized(Body->ToPlanetM(Eye - FromLocal(planet::Vec3d(Way.x, Way.y, 0.) * Back) * 100.));
				Sum = Sum + planet::surfaceColourAt(Body->Terrain(), D, Body->Terrain().sampleAt(D, 40.), 4., 40.).ground * .25;
			}
			const double Light = FMath::Max(.004, Sum.x*.25 + Sum.y*.6 + Sum.z*.15);
			// Light goes from grain to grain, which deepens the hue and takes the blue out first.
			const auto Deep = [Light](const double C, const double Power) { return .93 * FMath::Pow(FMath::Max(0., C / Light), Power) + .07; };
			EarthWant = planet::Vec3d(Deep(Sum.x, 1.3), Deep(Sum.y, 1.3), Deep(Sum.z, 1.6));
		}
		EarthNow = EarthNow + (EarthWant - EarthNow) * (bFirst ? 1. : 1. - FMath::Exp(-Dt / 3.));
		const double Low = planet::smoothstep(.2, .8, Air.dust) * (.35 + 1.3*FMath::Clamp(Air.gust, 0., 1.));
		EarthLow = bFirst ? Low : FMath::Lerp(Low, EarthLow, FMath::Exp(-Dt * 1.5));
		Paint->SetVectorParameterValue(TEXT("Earth"), FLinearColor(static_cast<float>(EarthNow.x), static_cast<float>(EarthNow.y), static_cast<float>(EarthNow.z), static_cast<float>(EarthLow)));
	}

	void Sand(const FVector& MoveMps, const planet::Vec3d& Shift, const planet::Vec3d& Wind, const double Dt, const double Gain)
	{
		const FVector2D Blow(Wind.x, Wind.y);
		const double Mps = Blow.Size();
		if (Sandy < .01 || Mps < 1. || !KnowsSand()) { return; }
		if (Blown.IsEmpty())
		{
			for (int32 I = 0; I < Veils + Grains; ++I)
			{
				auto U = [I](const uint32 Id) { return planet::precipitation::unit(0x77a1u + I * 7u + Id); };
				const double R = I < Veils ? 15.5 : 8.;
				Blown.Add({FVector2D((2. * U(0) - 1.) * R, (2. * U(1) - 1.) * R), I < Veils ? .02 + .10 * U(2) : -.55 * FMath::Loge(1. - .97 * U(2)), .6 + .9 * U(3), U(4)});
			}
		}
		const FVector2D Way = Blow / Mps;
		const FVector Along = FromLocal(planet::Vec3d(Way.X, Way.Y, 0.));
		for (int32 I = 0; I < Blown.Num(); ++I)
		{
			FBlown& B = Blown[I];
			const bool bVeil = I < Veils;
			const double R = bVeil ? 15.5 : 8.;
			// Grains hop: those near the ground are slower than the wind.
			const double Pace = bVeil ? .38 + .16 * B.Seed : .5 + .35 * FMath::Min(1., B.Height);
			B.At += Blow * (Pace * Dt) - FVector2D(Shift.x, Shift.y);
			B.At.X = planet::precipitation::wrap(B.At.X, R); B.At.Y = planet::precipitation::wrap(B.At.Y, R);
			const double Rank = B.Seed * .8, Shown = FMath::SmoothStep(Rank, Rank + .2, Sandy) * (1. - FMath::SmoothStep(.6 * R, R, B.At.Size()));
			if (Shown < .02) { continue; }
			const planet::Vec3d Spot(B.At.X + EyeM.x, B.At.Y + EyeM.y, 0.);
			const FIntPoint Cell = CellOf(Spot);
			const FColumn& C = Column(Cell);
			const bool bKnown = C.Cell == Cell && C.Top > -399.;
			if (bSheltered || (bKnown && C.Top > EyeM.z + 1.)) { continue; }
			// The traced columns are a step apart: follow the slope between them.
			double Top = Floor;
			FVector Lie = Along;
			if (bKnown)
			{
				const FVector N = C.Normal.IsNearlyZero() ? Up : C.Normal;
				Top = C.Top - (N.Dot(East) * (Spot.x - Cell.X * Step) + N.Dot(North) * (Spot.y - Cell.Y * Step)) / FMath::Max(.35, N.Dot(Up));
				Lie = FVector::VectorPlaneProject(Along, N).GetSafeNormal();
			}
			const double Half = bVeil ? .072 + .104 * B.Size : 0.;
			const FVector At = FromLocal(planet::Vec3d(B.At.X, B.At.Y, Top - EyeM.z + B.Height + Half * .7));
			const double Range = At.Size();
			if (Range < .5 || At.Dot(View) < -.1) { continue; }
			if (bVeil)
			{
				// They swell and sink in slow waves that run with the wind.
				const double Wave = .55 + .45 * FMath::Sin(Time * 1.3 + (Spot.x * Way.X + Spot.y * Way.Y) * .35 + 2.1 * FMath::Sin((Spot.x * Way.Y - Spot.y * Way.X) * .4));
				const FVector Tall = FVector::CrossProduct(Lie, At / Range).GetSafeNormal() * Half;
				Quad(At, Tall, Lie * (.8 + 1.5 * B.Size), Kind + 3. + .98 * B.Seed, .28 * Shown * Wave * Gain);
			}
			else
			{
				FVector V = Along * (Mps * Pace) - MoveMps;
				V -= At / Range * (At / Range).Dot(V);
				const FVector Tail = V * .006 + Along * .004;
				Quad(At, FVector::CrossProduct(Tail, At / Range).GetSafeNormal() * (.0012 + .0006 * Range), Tail, Kind + 5., .5 * Shown * Gain * FMath::SmoothStep(.7, 1.8, Range)); // (one before the lens drew a long line)
			}
		}
	}

	// Air trembling over hot sand: by day on a desert world, near the ground, while no dust hides the sun.
	void Shimmer(AActor& Owner, const APlanetActor* Body, const FVector& Eye, const FVector& ToSun, const bool bCabin, const double Dt)
	{
		static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("NoHeatHaze"));
		if (bOff || bNoHaze) { return; }
		double Want = 0.;
		FVector Zenith = FVector::UpVector;
		if (Body && !bCabin && Body->Visual().Archetype == EPlanetArchetype::Desert)
		{
			Zenith = Body->UpAt(Eye);
			const planet::Vec3d P = Body->ToPlanetM(Eye);
			const double Above = planet::length(P) - Body->Terrain().radiusM() - Body->Terrain().heightAt(planet::normalized(P));
			// The ground is hottest after noon; low sun and strong wind cool it.
			Want = FMath::SmoothStep(.28, .75, Zenith.Dot(ToSun)) * (1. - FMath::SmoothStep(60., 500., Above)) * (1. - FMath::Min(1., Air.dust * 1.5))
				* (1. - .7 * FMath::SmoothStep(7., 15., planet::length(Air.windMps)));
		}
		Heat = FMath::Lerp(Want, Heat, FMath::Exp(-Dt / 2.5));
		if (Heat < .01) { if (Haze.IsValid() && Haze->bEnabled) { Haze->bEnabled = false; } return; }
		if (!Haze.IsValid())
		{
			UMaterialInterface* Look = LoadWeatherAsset<UMaterialInterface>(TEXT("M_HeatHaze"));
			bNoHaze = Look == nullptr;
			if (bNoHaze) { return; }
			Haze = NewObject<UPostProcessComponent>(&Owner, NAME_None, RF_Transient);
			Haze->bUnbound = true;
			HazeLook = UMaterialInstanceDynamic::Create(Look, Haze.Get());
			Haze->Settings.AddBlendable(HazeLook.Get(), 1.f);
			Owner.AddInstanceComponent(Haze.Get()); // (keeps it alive)
			Haze->RegisterComponent();
		}
		Haze->bEnabled = true;
		HazeLook->SetVectorParameterValue(TEXT("Zenith"), FLinearColor(static_cast<float>(Zenith.X), static_cast<float>(Zenith.Y), static_cast<float>(Zenith.Z), static_cast<float>(Heat)));
	}

	void Frame(UWorld& World, const APlanetActor* Body, const FVector& Eye, const FVector& Ahead,
		const FVector& ToSun, const AActor* Ignore, bool bCabin, bool bWeather, double Dt)
	{
		const FVector Delta = (Eye - LastEye) * .01;
		// (Set down somewhere else, or only flying? At 1 km/s every step is longer than sixty metres, and each brought the storm of one who stands still.)
		const bool bLeapt = Travel.Jumped(Delta.X * 100., Delta.Y * 100., Delta.Z * 100., Dt) || PriorSpeed();
		const bool bArrival = Body != LastBody.Get() || (Delta.SizeSquared() > 3600. && bLeapt);
		const FVector Vertical = Body ? Body->UpAt(Eye) : Up;
		const double Sunlight = Vertical.Dot(ToSun);
		const double Day = FMath::SmoothStep(-.092, .38, Sunlight) * (.56 + .44*FMath::Clamp(Sunlight, 0., 1.));
		Air = bWeather && Body ? Body->WeatherAt(Eye) : planet::Weather{};
		SpaceCloudscape::Dusty(Air.dust, Dt, bArrival);
		SpaceCloudscape::Stir(Air.shower, planet::length(Air.windMps), Dt, bArrival);
		Overcast(World, bWeather ? Body : nullptr, Eye, Dt, bArrival);
		Wet(World, Day, Dt, bArrival, !Body || Body->Visual().Archetype == EPlanetArchetype::Desert || Body->Visual().Archetype == EPlanetArchetype::Volcanic);
		LastBody = Body;
		LastEye = Eye;
		Time += Dt;
		Used = Rendered = Splashes = Blocked = Queries = 0;
		bRoof = false;
		bSheltered = false;
		Speed = bArrival || Dt < .0001 ? 0. : Delta.Size() / Dt;
		Stepped = bArrival ? FVector::ZeroVector : Delta;
		// (Calmed, or an uneven frame rate would show in the gusts.)
		Stride = SpaceRainSpeed::Stride(bArrival ? 0. : Stride, bArrival ? 0. : Delta.Size(), Dt);
		const double Fall = FMath::Clamp(static_cast<double>(LocalFallGain.GetValueOnGameThread()), .0, 2.);
		const double Gain = Fall * (PriorSpeed() ? 1.-FMath::SmoothStep(75., 185., Speed) : SpaceRainSpeed::Drops(Speed));
		Whole = PriorSpeed() ? Gain : Fall;
		VeilDrawn = 0.;
		VeilAt = -1;
		const bool bFalling = Air.shower >= .006 && Gain >= .008;
		const double Snowy = Speed > 40. ? 0. : SnowOf(Body, Eye, Dt, bArrival);
		Sandy = Speed > 40. ? 0. : FMath::Max(SandOf(Air, Body), Snowy);
		Kind = Snowy > 0. ? 10. : 0.;
		Whirls = WhirlsOf(Air, Body, Sunlight);
		if (bArrival) { Devils.Reset(); }
		const bool bDry = Sandy < .01 && Whirls < .01 && Devils.IsEmpty() && (PriorSpeed() || Air.dust < .2);
		if (!Body || (!bFalling && bDry && (Ground.film + Ground.frost < .025 || Speed > 185.)) || (PriorSpeed() && Speed > 185.) || !Create(World))
		{
			if (bActive && Mesh.IsValid()) { Mesh->SetVisibility(false); }
			bActive = bHasGrid = false;
			EndSurvey();
			return;
		}

		bSheltered = bCabin;
		View = Ahead;
		const bool bNew = !bHasGrid || bArrival;
		const bool bReset = bNew || (PriorSpeed() && Delta.SizeSquared() > 144.) ||
			(Eye-Origin).SizeSquared() > FMath::Square(41000.) || Vertical.Dot(Up) < .999995;
		if (bReset)
		{
			Up = Vertical;
			Up.FindBestAxisVectors(East, North);
			Origin = Eye;
			for (auto& C : Cache) { C = FColumn{}; }
		}
		EyeM = ToLocal(Eye - Origin)*.01;
		Cover(World, *Body, Eye, Ignore, bReset, Dt);
		bHasGrid = true;
		UpdateSurvey(bReset);
		if (!bFalling && bDry)
		{
			if (bActive) { Mesh->SetVisibility(false); }
			bActive = false;
			return;
		}
		const auto& Overhead = Column(CellOf(EyeM));
		bRoof = Overhead.Cell == CellOf(EyeM) && Overhead.Top > EyeM.z + .06;
		const bool bStill = PriorSpeed() ? bReset : bNew; // (a new origin on the way is no reason to take the rain for that of one who stands still)
		const auto Shift = bStill ? planet::Vec3d{} : ToLocal(Delta);
		const auto Wind = ToLocal(PlanetUnreal::Direction(Air.windMps));
		const FVector MoveMps = bStill || Dt < .0001 ? FVector::ZeroVector : Delta / Dt;
		WhereX = FMath::Fmod(WhereX + Shift.x - Wind.x*.9*Dt, 50000.);
		WhereY = FMath::Fmod(WhereY + Shift.y - Wind.y*.9*Dt, 50000.);
		const double Crossed = SpaceRainSpeed::Crossed(FMath::Max(Stride, planet::length(Shift)));
		Ride = FVector2D(FMath::Fmod(Ride.X + Shift.x*Crossed - Wind.x*.9*Dt, 200000.), FMath::Fmod(Ride.Y + Shift.y*Crossed - Wind.y*.9*Dt, 200000.));
		// The eye's way and the wind's, each by itself (short enough for a float to know a millimetre).
		Went = FVector2D(FMath::Fmod(Went.X + Shift.x, 4096.), FMath::Fmod(Went.Y + Shift.y, 4096.));
		Gone = FVector2D(FMath::Fmod(Gone.X + Wind.x*Dt, 4096.), FMath::Fmod(Gone.Y + Wind.y*Dt, 4096.));

		const int32 Detail = FSpaceOptions::Get().Detail;
		const double Falls = Air.shower * (1. - Air.snowFraction);
		Pour = bKnowsPour && Detail > 0 ? FMath::SmoothStep(.15, .80, Falls) : 0.;
		const int32 N = Detail >= 2 || Pour > .3 ? Particles.Num() : (Detail == 0 ? 1220 : 2080);
		const double Falling = Streaks > 0. && !PriorSpeed() ? Fall * SpaceRainSpeed::DropsKept(Speed, Streaks) : Gain;
		if (Pour > .01) { Downpour(MoveMps, Shift, Wind, Dt, Falling); }
		for (int32 I = 0; I < N; ++I)
		{
			FParticle& P = Particles[I];
			P.advance(Shift, Wind, Time, Dt, Air.snowFraction);
			Draw(P, MoveMps, East, P.snow(Air.snowFraction) ? Gain : Falling);
		}
		// Heavy snow takes the sight as well, the sooner the harder it blows.
		static const bool bNoSnowVeil = FParse::Param(FCommandLine::Get(), TEXT("NoSnowVeil"));
		const double White = Air.shower * Air.snowFraction, Hard = FMath::SmoothStep(4., 14., planet::length(Wind) * (.7 + .6*FMath::Clamp(Air.gust, 0., 1.)));
		if (White > .02 && Pour < .05 && !bSheltered && !bNoSnowVeil && Detail > 0)
		{
			VeilDrawn = Shroud(EVeil::Snow, FMath::Lerp(1800., FMath::Lerp(200., 42., Hard), FMath::SmoothStep(.05, .85, White)), Wind,
				FMath::SmoothStep(.02, .20, White)*Whole*planet::smoothstep(1400., 900., EyeM.z - Floor), 1.4*Hard*White, bRoof || Speed > 25. ? 0. : FMath::SmoothStep(.03, .8, White));
		}
		Rendered = Used;
		Earthen(Body, Eye, Wind, Dt, bArrival);
		if (Body) { Smother(*Body, Eye, Shift, Wind, Dt, Gain); }
		Sand(MoveMps, Shift, Wind, Dt, Gain * (1. - .6 * FMath::SmoothStep(.35, .9, Air.dust))); // (in the thick of a dust storm no sun falls on it)
		if (Body) { Whirl(*Body, Eye, Wind, Dt, Whole); } // (seen from far off, like a tree)
		const double Rain = Air.shower * (1. - Air.snowFraction) * Gain;
		if (Rain > .18 && Detail > 0 && Speed < 10. && !bSheltered)
		{
			if (bKnowsVeil && Pour > .1)
			{
				// Drops bursting all over the ground: a mat on each traced cell, the bursts are the material's.
				for (const FColumn& C : Cache)
				{
					if (C.Expiry < Time || C.Top < EyeM.z - 14. || C.Top > EyeM.z + 6. || C.Normal.Dot(Up) < .5) { continue; }
					const FVector At = FromLocal(planet::Vec3d(C.Cell.X*Step, C.Cell.Y*Step, C.Top) - EyeM) + C.Normal*.016;
					const double Away = At.Size();
					if (At.Dot(View) < -1.5 || Away > 17.) { continue; }
					const FVector A = FVector::VectorPlaneProject(East, C.Normal).GetSafeNormal(), B = C.Normal.Cross(A);
					Quad(At, A*(Step*.5), B*(Step*.5), 90. + .98*C.Pulse, .85*Pour*Rain*planet::smoothstep(17., 9., Away));
				}
			}
			const uint32 Drops = 1u + static_cast<uint32>(FMath::RoundToInt32(13.*Pour));
			for (uint32 Which = 0; Which < Drops; ++Which) { for (const auto& C : Cache) { Impact(C, Rain, Which); } }
		}
		for (int32 I = 4*Used; I < 4*LastUsed; ++I) { Points[I] = FVector::ZeroVector; }
		LastUsed = Used;
		Stands = Eye;
		Mesh->SetWorldLocation(Eye);
		Mesh->UpdateMeshSection(0, Points, {}, UV, Payload, {}, {}, {}, {});
		if (!bActive) { Mesh->SetVisibility(true); }
		bActive = true;
	}
};

double ASpaceGameMode::UpdatePrecipitation(const APlanetActor* Body, const FVector& ViewCm, const FVector& ToSun, const double Dt)
{
	if (!Precipitation) { Precipitation = MakeShared<FSpacePrecipitation>(); }
	const auto* PC = GetWorld()->GetFirstPlayerController();
	FVector Eye = ViewCm;
	FRotator Rotation = FRotator::ZeroRotator;
	if (PC)
	{
		PC->GetPlayerViewPoint(Eye, Rotation);
		if (FVector::DistSquared(Eye, ViewCm) > FMath::Square(40000.)) { Eye = ViewCm; }
	}
	const bool bOnShip = Ship && Ship->HasPilot();
	const bool bCabin = bOnShip ? !Ship->IsThirdPersonCamera() : Walker && Walker->IsAboard();
	Precipitation->Stems.Update(*GetWorld(), Body, Walker.Get(), Ship.Get(), Eye, FMath::Max(0.,Dt));
	Precipitation->Frame(*GetWorld(), Body, Eye, Rotation.Vector(), ToSun, Walker.Get(), bCabin,
		bCirculation, FMath::Max(0., Dt));
	Precipitation->Shimmer(*this, Body, Eye, ToSun, bCabin, FMath::Max(0., Dt));
	SpaceCloudscape::Veiled(Precipitation->PriorSpeed() ? 1. : Precipitation->VeilDrawn);
	SpaceStorm::Tick(*GetWorld(), Eye, FMath::Max(0., Dt), bCabin);
	SpaceDailyRain::Falling = Precipitation->Air.shower;
	SpaceDailyRain::SnowLies = Precipitation->White(Body, Eye, FMath::Max(0., Dt));
	static double Told = 0.;
	if ((Told -= Dt) <= 0. && Precipitation->Air.shower + Precipitation->Air.dust > .05)
	{
		Told = 5.;
		UE_LOG(LogTemp, Display, TEXT("[Weather] at the eye: rain %.2f pour %.2f dust %.2f wind %.1f m/s, %d forms drawn, veil %.2f, %.2f m before the eye, at %.0f m/s"),
			Precipitation->Air.shower, Precipitation->Pour, Precipitation->Air.dust, planet::length(Precipitation->Air.windMps), Precipitation->Used, Precipitation->VeilDrawn, Precipitation->Before, Precipitation->Speed);
	}
	return Precipitation->Air.shower;
}

int32 ASpaceGameMode::CoverContacts() const
{
	return Precipitation ? Precipitation->Stems.LoadedPads() : 0;
}

double ASpaceGameMode::CoverPressure() const
{
	if (!Precipitation || !Precipitation->Stems.Published()) { return 0.; }
	return Precipitation->Stems.Source() * Precipitation->Stems.Strength();
}

FString ASpaceGameMode::DescribePrecipitation() const
{
	if (!Precipitation) { return TEXT("inactive"); }
	const FSpacePrecipitation& P = *Precipitation;
	const float Deck = bCirculation && CloudLook ? CloudLook->K2_GetScalarParameterValue(TEXT("CloudCoverage")) : -1.f;
	return FString::Printf(TEXT("fall=%.3f snow=%.3f film=%.3f frost=%.3f visible=%d blocked=%d rings=%d probes=%d shelter=%d roof=%d speed=%.1f sky=%.3f hard=%d pressure=%d/%.3f writes=%d"),
		P.Air.shower, P.Air.snowFraction, P.Ground.film, P.Ground.frost, P.Rendered, P.Blocked, P.Splashes,
		P.Queries, P.bSheltered, P.bRoof, P.Speed, Deck, P.HardSurfaces, P.Stems.Source(), P.Stems.Strength(), P.Stems.Published());
}

bool ASpaceGameMode::CheckWeatherView(const int32 ViewId) const
{
	if (!Precipitation) { return false; }
	const FSpacePrecipitation& P = *Precipitation;
	if (!Planet || !bCirculation) { return P.Rendered == 0; }
	const auto Climate = Planet->Climate();
	const auto Mode = Climate.pattern;
	// Read back the actual volume material. Particle and wetness checks
	// alone can pass while a fresh game is still rendering the default sky.
	if (!CloudLook || AtmosphereBody.Get() != Planet.Get()) { return false; }
	if (FMath::Abs(CloudLook->K2_GetScalarParameterValue(TEXT("CloudCoverage"))
		- planet::weatherFrame(Climate, 0.).coverage) > .001) { return false; }
	if (FMath::Abs(CloudLook->K2_GetScalarParameterValue(TEXT("CloudRadiusM")) - Climate.radiusM) > .5) { return false; }
	if (ViewId >= 109) { return P.Air.shower == 0. && P.Rendered == 0; }
	if (Mode == planet::WeatherPattern::Clear) { return P.Rendered == 0 && P.Air.shower == 0.; }
	if (Mode != planet::WeatherPattern::Natural && ViewId <= 106)
	{
		const bool bSnow = Mode == planet::WeatherPattern::Snow;
		if (P.Air.shower < .75 || (P.Air.snowFraction > .5) != bSnow) { return false; }
		if (bSnow ? P.Ground.frost < .5 : P.Ground.film < .5) { return false; }
	}
	if (P.Air.shower < .25) { return true; }
	if (LocalFallGain.GetValueOnGameThread() <= 0.f) { return P.Rendered == 0; }
	if (ViewId == 104) { return P.bRoof && P.Blocked > 0; }
	return P.Rendered > 20;
}
