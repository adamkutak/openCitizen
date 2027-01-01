#include "SpaceWyvernEntry.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "ProceduralMeshComponent.h"
#include "SpaceGameMode.h"
#include "SpaceShip.h"
#include "SpaceWyvernAero.h"

namespace
{
	TAutoConsoleVariable<float> WyvernEntryGain(TEXT("space.WyvernEntry"), 1.f,
		TEXT("Hot leading edges and their cockpit illumination, 0 off to 2 double. Instruments continue running."));
}

TSharedPtr<FSpaceWyvernEntry> FSpaceWyvernEntry::Build(UStaticMeshComponent& Hull)
{
	static const bool bOmit = FParse::Param(FCommandLine::Get(),TEXT("NoWyvernEntry"));
	if (bOmit || !Hull.GetOwner()) { return {}; }
	const FString Package = TEXT("/Game/Art/Ships/V7/Wyvern/Refit/M_WyvernEntry");
	if (!FPackageName::DoesPackageExist(Package)) { return {}; }
	auto* Material = LoadObject<UMaterialInterface>(nullptr,*(Package+TEXT(".M_WyvernEntry")));
	if (!Material) { return {}; }
	auto Result = MakeShared<FSpaceWyvernEntry>();
	auto* Sheet = NewObject<UProceduralMeshComponent>(Hull.GetOwner());
	Sheet->SetupAttachment(&Hull);
	Sheet->SetMobility(EComponentMobility::Movable);
	Sheet->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Sheet->SetGenerateOverlapEvents(false);
	Sheet->SetCanEverAffectNavigation(false);
	Sheet->SetCastShadow(false);
	Sheet->bAffectDynamicIndirectLighting = false;
	Sheet->bAffectDistanceFieldLighting = false;
	Sheet->SetVisibility(false);
	auto* Instance = UMaterialInstanceDynamic::Create(Material,Sheet);
	Sheet->SetMaterial(0,Instance);
	Sheet->SetTranslucentSortPriority(1);
	Sheet->RegisterComponent();
	Result->Surface = Sheet;
	Result->Film = Instance;

	// Keep the glass clear. Bring the orange bounce onto the canopy
	// frame, the pilot's hands and the machined edges of both consoles.
	for (int32 I=0; I<2; ++I)
	{
		auto* Lamp = NewObject<UPointLightComponent>(Hull.GetOwner());
		Lamp->SetupAttachment(&Hull);
		Lamp->SetMobility(EComponentMobility::Movable);
		Lamp->SetRelativeLocation(FVector(734.,I ? 62. : -62.,142.));
		Lamp->SetIntensityUnits(ELightUnits::Lumens);
		Lamp->SetIntensity(0.f);
		Lamp->SetLightColor(FLinearColor(1.f,.183f,.044f));
		Lamp->SetAttenuationRadius(168.f);
		Lamp->SetSourceRadius(29.f);
		Lamp->SetSourceLength(31.f);
		Lamp->SetSpecularScale(.45f);
		Lamp->SetCastShadows(false);
		Lamp->SetVisibility(false);
		Lamp->MaxDrawDistance = 7500.f;
		Lamp->RegisterComponent();
		Result->Bounce[I] = Lamp;
	}
	return Result;
}

void FSpaceWyvernEntry::Remove()
{
	if (Surface.IsValid()) { Surface->DestroyComponent(); }
	for (auto& Light : Bounce) { if (Light.IsValid()) { Light->DestroyComponent(); } }
}

void FSpaceWyvernEntry::Shape(UProceduralMeshComponent& Component, const spaceflight::entry::Thermal& Heat, bool bSwept, bool bIntakes)
{
	using namespace spaceflight::entry;
	const bool bFirst = Positions.IsEmpty();
	Positions.SetNumUninitialized(Sections*Chords);
	for (int32 I=0; I<Sections; ++I)
	{
		for (int32 J=0; J<Chords; ++J)
		{
			const auto P = Point(Heat,I-HalfSpan,Stream[J],bSwept,bIntakes);
			Positions[I*Chords+J] = FVector(P.x,P.y,P.z)*100.;
		}
	}
	// Only positions change in flight. The surface coordinates and
	// topology are constant across all angles of attack.
	if (!bFirst)
	{
		Component.UpdateMeshSection_LinearColor(0,Positions,{},{},{},{},{},{},{},false);
		return;
	}
	TArray<FVector2D> Beam;
	TArray<FVector2D> Arc;
	TArray<int32> Faces;
	Beam.Reserve(Positions.Num());
	Arc.Reserve(Positions.Num());
	Faces.Reserve(6*(Sections-1)*(Chords-1));
	double RakeM[HalfSpan+1]{};
	for (int32 I=1; I<=HalfSpan; ++I)
	{
		const auto& A = Profile(I-1,bSwept,bIntakes);
		const auto& B = Profile(I,bSwept,bIntakes);
		RakeM[I] = RakeM[I-1]+FVector(A.Front-B.Front,A.Beam-B.Beam,A.Centre-B.Centre).Size();
	}
	for (int32 I=0; I<Sections; ++I)
	{
		const int32 Row = I-HalfSpan;
		const double Side = Row<0 ? -1. : 1.;
		const auto& S = Profile(FMath::Abs(Row),bSwept,bIntakes);
		const double Tip = 1.-Thermal::Ramp(10.77,11.32,S.Beam);
		for (int32 J=0; J<Chords; ++J)
		{
			Beam.Emplace(Stream[J],Side*S.Beam);
			Arc.Emplace(Side*RakeM[FMath::Abs(Row)],Tip);
			if (I>0 && J>0)
			{
				const int32 K = I*Chords+J;
				Faces.Append({K-Chords-1,K-1,K, K,K-Chords,K-Chords-1});
			}
		}
	}
	Component.CreateMeshSection_LinearColor(0,Positions,Faces,{},Beam,Arc,{},{},{},{},false,false);
}

void FSpaceWyvernEntry::Tick(const ASpaceShip& Ship, const double Dt, bool bInside)
{
	CpuMs = 0.;
	auto* Sheet = Surface.Get();
	auto* Glow = Film.Get();
	if (!Sheet || !Glow) { return; }
	const auto& Heat = Ship.LeadingEdge();
	const float Gain = FMath::Clamp(WyvernEntryGain.GetValueOnGameThread(),0.f,2.f);
	if (Gain<=0.f || !Heat.Visible())
	{
		if (bVisible)
		{
			Sheet->SetVisibility(false);
			for (auto& Light : Bounce) { if (Light.IsValid()) { Light->SetVisibility(false); } }
			bVisible = false;
			LastLumens = 0.f;
		}
		return;
	}

	const double Started = FPlatformTime::Seconds();
	const auto* World = Ship.GetWorld();
	const auto* Viewer = World ? World->GetFirstPlayerController() : nullptr;
	if (Ship.HasPilot() && Viewer && Viewer->PlayerCameraManager && Viewer->GetViewTarget()!=&Ship)
	{
		bInside = Ship.IsInCabin(Ship.RidingLens(Viewer->PlayerCameraManager->GetCameraLocation()));
	}
	const auto* Realm = World ? World->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	const FVector Up = Ship.Body() ? Ship.Body()->UpAt(Ship.GetActorLocation()) : FVector::UpVector;
	const FVector Sun = Realm ? PlanetUnreal::Direction(planet::normalized(Realm->SunPlace())) : Up;
	// The emissive area is much larger than a navigation lamp. Leave
	// exposure headroom on the day side and fall away at twilight so
	// night adaptation still reveals the nose and cockpit structure.
	const double Day = FMath::SmoothStep(-.107,.46,Sun.Dot(Up));
	// Match the brighter daylight exposure inside the cockpit. The hot
	// frame catches a broad amber reflection while the glass stays clear.
	const double Scale = Gain*(.0054+.9946*Day);
	const double SurfaceGain = .243*Gain*(.018+.982*Day);
	const FVector Pose(Heat.Sheath,Heat.Slip,Heat.Incidence);
	Delay -= Dt;
	if (!bVisible || (Delay<=0. && !LastPose.Equals(Pose,.009)))
	{
		const auto* Aero = Ship.AeroEquipment();
		Shape(*Sheet,Heat,Aero!=nullptr,Aero && Aero->PressureSkin());
		Delay = 1./28.;
		LastPose = Pose;
	}
	Glow->SetVectorParameterValue(TEXT("Flight"),FLinearColor(Heat.Sheath,Heat.Skin,FMath::Min(1.,Heat.AirspeedMps/4000.)));
	Glow->SetVectorParameterValue(TEXT("Flow"),FLinearColor(Heat.Slip*3.,Heat.Incidence*3.,SurfaceGain));
	Glow->SetVectorParameterValue(TEXT("Eye"),FLinearColor(bInside ? 1.f : 0.f,0.f,0.f));
	if (!bVisible) { Sheet->SetVisibility(true); }
	Phase += Dt*(.55+.45*Heat.Sheath);
	LastLumens = static_cast<float>(Scale*(79500.*Heat.Sheath*Heat.Sheath+5820.*Heat.Skin*Heat.Skin));
	for (int32 I=0; I<2; ++I)
	{
		if (auto* Lamp = Bounce[I].Get())
		{
			const double Flare = .931+.058*FMath::Sin(Phase*19.7+1.8*I)+.041*FMath::Sin(Phase*29.1+I);
			Lamp->SetIntensity(LastLumens*static_cast<float>(Flare*(1.+Heat.Slip*(I ? -.83 : .83))));
			if (!bVisible) { Lamp->SetVisibility(true); }
		}
	}
	bVisible = true;
	CpuMs = 1000.*(FPlatformTime::Seconds()-Started);
}
