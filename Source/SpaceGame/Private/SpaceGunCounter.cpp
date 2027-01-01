#include "SpaceGunCounter.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	struct FDisplay
	{
		TWeakObjectPtr<UStaticMeshComponent> Gun;
		TArray<TWeakObjectPtr<UStaticMeshComponent>> Bars;
		int32 Shown = -1;
		TWeakObjectPtr<UMaterialInstanceDynamic> Ink; // the lit strokes
		TWeakObjectPtr<const APostProcessVolume> Eye; // what the picture is exposed for
		float Glow = -1.f;
	};

	constexpr int32 Digits = 2, Strokes = 7, Pips = 6;
	/** Where the display is on the gun and which way it looks (Tools/blender/make_weapons.py, "screen(base" and "screen(upper"), in centimetres. */
	struct FPlace { FVector Middle, Out; };
	const FPlace OnRifle{FVector(-1.3, 0., 14.9), FVector(-1., 0., 1.)}, OnPistol{FVector(-5.55, 0., 9.75), FVector(-25., 0., 3.)};

	FTransform Bar(const FPlace& On, const double X0, const double Y0, const double X1, const double Y1, const double Deep, const bool bLean)
	{
		const FVector Out = On.Out.GetSafeNormal(), Right(0., 1., 0.), Up = FVector(Out.Z, 0., -Out.X);
		const double Y = (Y0+Y1)*.5, X = (X0+X1)*.5+(bLean ? .12*Y : 0.);
		return FTransform(FRotationMatrix::MakeFromXY(Out, Right).ToQuat(), On.Middle+Right*X+Up*Y+Out*Deep, FVector(.01, X1-X0, Y1-Y0)*.01);
	}

	/** The figures cut into the model showed through in front of the live ones: 28 read as 38. Now they are as black as the plate, and plate and figures lie clear in front of them. */
	bool Clear()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCounterFront"));
		return !bPrior;
	}

	void Build(FDisplay& It, UStaticMeshComponent* Gun, const FPlace& On)
	{
		It.Bars.Reset();
		It.Shown = -1;
		It.Gun = Gun;
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		UMaterialInterface* Plain = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Prop.M_Prop"));
		bool bScreen = false;
		for (const FName& Slot : Gun->GetMaterialSlotNames()) { bScreen |= Slot.ToString().Contains(TEXT("gun_screen")); }
		if (!Cube || !Plain || !bScreen) { UE_LOG(LogTemp, Warning, TEXT("[gun counter] no display on %s"), *GetNameSafe(Gun->GetStaticMesh())); return; }
		const auto Surface = [&](const FLinearColor& Colour)
		{
			UMaterialInstanceDynamic* Out = UMaterialInstanceDynamic::Create(Plain, Gun);
			Out->SetVectorParameterValue(TEXT("Color"), Colour);
			Out->SetScalarParameterValue(TEXT("Metallic"), 0.f);
			Out->SetScalarParameterValue(TEXT("Roughness"), 1.f);
			return Out;
		};
		// Dull black behind the figures: the gun's own dark metal goes white in the sun.
		UMaterialInstanceDynamic* Dark = Surface(FLinearColor(.0015f, .002f, .0025f));
		UMaterialInstanceDynamic* Lit = Surface(FLinearColor::Black);
		It.Ink = Lit;
		It.Glow = -1.f;
		for (TActorIterator<APostProcessVolume> Each(Gun->GetWorld()); Each; ++Each) { if (Each->bUnbound && Each->Settings.bOverride_AutoExposureMinBrightness) { It.Eye = *Each; break; } }
		const auto Add = [&](const FTransform& At, UMaterialInterface* Skin)
		{
			UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Gun->GetOwner());
			Piece->SetStaticMesh(Cube);
			Piece->SetMaterial(0, Skin);
			Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Piece->SetCanEverAffectNavigation(false);
			Piece->SetCastShadow(false);
			Piece->SetupAttachment(Gun);
			Piece->SetRelativeTransform(At);
			Piece->RegisterComponent();
			It.Bars.Add(Piece);
		};
		// From the gun's skin outwards. The figures in the model end at -.065, but the engine keeps the points of the gun on a grid of up to an eighth of a
		// centimetre: drawn, they came out as far as +.04 and ate holes in the live ones.
		const double Plate = Clear() ? .085 : -.052, Figures = Clear() ? .115 : -.042;
		if (Clear())
		{
			const TArray<FName> Slots = Gun->GetMaterialSlotNames();
			for (int32 I = 0; I < Slots.Num(); ++I) { if (Slots[I].ToString().Contains(TEXT("gun_screen"))) { Gun->SetMaterial(I, Dark); } }
		}
		Add(Bar(On, -1.02, -.62, 1.02, .62, Plate, false), Dark);
		constexpr double High = .74, Wide = High*.52, Thick = High*.13, Gap = High*.24, Rise = High*.14, End = Thick*.35;
		constexpr double Whole = Digits*Wide+(Digits-1)*Gap;
		for (int32 I = 0; I < Digits; ++I)
		{
			const double X = -Whole*.5+I*(Wide+Gap), T = High*.5;
			// a b c d e f g
			const double At[Strokes][4] = {{X+End, T-Thick, X+Wide-End, T}, {X+Wide-Thick, End, X+Wide, T-End}, {X+Wide-Thick, -T+End, X+Wide, -End}, {X+End, -T, X+Wide-End, -T+Thick},
				{X, -T+End, X+Thick, -End}, {X, End, X+Thick, T-End}, {X+End, -Thick*.5, X+Wide-End, Thick*.5}};
			for (const auto& S : At) { Add(Bar(On, S[0], S[1]+Rise, S[2], S[3]+Rise, Figures, true), Lit); }
		}
		for (int32 I = 0; I < Pips; ++I)
		{
			const double Each = Whole/Pips, X = -Whole*.5+I*Each;
			Add(Bar(On, X+Each*.12, -High*.5-Thick*2.6+Rise, X+Each*.88, -High*.5-Thick*1.2+Rise, Figures, true), Lit);
		}
	}
}

void SpaceGunCounter::Show(UStaticMeshComponent* Rifle, const int32 Rounds, const int32 Full, const bool bPistol)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorGunCounter"));
	static FDisplay Both[2];
	FDisplay& It = Both[bPistol ? 1 : 0];
	if (bPrior || (bPistol && !Clear()) || !Rifle || !Rifle->GetStaticMesh()) { return; }
	if (It.Gun.Get() != Rifle || (It.Bars.Num() && !It.Bars[0].IsValid())) { Build(It, Rifle, bPistol ? OnPistol : OnRifle); }
	if (It.Bars.Num() < 1+Digits*Strokes+Pips) { return; }
	const int32 Count = FMath::Clamp(Rounds, 0, 99);
	// (Put away or holstered, the parts go with the gun.)
	{
		// As a real one does, it brightens with the day: what reads well in a hold is lost in the sun. Amber for the last quarter.
		const float Day = It.Eye.IsValid() ? FMath::SmoothStep(8.5f, 11.8f, It.Eye->Settings.AutoExposureMinBrightness) : 0.f;
		const bool bLow = Count <= FMath::Max(Full/4, 5);
		const float Want = FMath::Lerp(1.f, 11.f, Day)*(bLow ? -1.f : 1.f);
		if (UMaterialInstanceDynamic* Ink = It.Ink.Get(); Ink && FMath::Abs(Want-It.Glow) > .02f)
		{
			It.Glow = Want;
			Ink->SetVectorParameterValue(TEXT("Glow"), (bLow ? FLinearColor(1050.f, 330.f, 24.f) : FLinearColor(60.f, 900.f, 1050.f))*FMath::Abs(Want));
		}
	}
	const int32 Now = Rifle->IsVisible() ? Count*100+FMath::DivideAndRoundUp(Count*Pips, FMath::Max(Full, 1)) : -2;
	if (Now == It.Shown) { return; }
	It.Shown = Now;
	static const uint8 Lit[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
	const auto Set = [&](const int32 Index, const bool bOn) { if (It.Bars[Index].IsValid()) { It.Bars[Index]->SetVisibility(bOn && Now >= 0); } };
	Set(0, true);
	for (int32 I = 0; I < Digits; ++I)
	{
		const int32 Figure = I == 0 ? Count/10 : Count%10;
		for (int32 S = 0; S < Strokes; ++S) { Set(1+I*Strokes+S, (Lit[Figure] >> S) & 1); }
	}
	for (int32 I = 0; I < Pips; ++I) { Set(1+Digits*Strokes+I, I < Now%100); }
}
