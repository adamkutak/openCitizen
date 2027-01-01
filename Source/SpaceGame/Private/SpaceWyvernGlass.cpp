#include "SpaceWyvernGlass.h"

#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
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
#include "SpaceDiegeticScreen.h"
#include "SpaceGameMode.h"
#include "SpaceShip.h"
#include "SpaceWyvernSecond.h"
#include "SpaceWyvernHelm.h"

namespace
{
	TAutoConsoleVariable<float> CanopyWeather(TEXT("space.WyvernGlass"),1.f,
		TEXT("Visibility of water and frost on the Wyvern's glazing. 0 is clean, 1 is natural."));
	TAutoConsoleVariable<int32> CanopyOptics(TEXT("space.WyvernGlassOptics"),1,
		TEXT("Reflected atmosphere and planet limb on the outside of Wyvern panes. Zero selects the simple blue coating."));

	planet::Vec3d CanopyLocal(const FVector& V) { return {V.X,V.Y,V.Z}; }
	FVector CanopyMotion(const planet::Vec3d& V) { return FVector(V.x,V.y,V.z); }
}

UMaterialInterface* FSpaceWyvernGlass::Coating()
{
	static const bool bUse = !FParse::Param(FCommandLine::Get(),TEXT("NoWyvernGlass"));
	// (The second ship's pane has another outline: with the first one's coat its contacts ran across the view.)
	static const FString Own(TEXT("/Game/Art/Ships/V7/Wyvern/Second/M_Wyvern2Canopy"));
	static const FString Package = wyvern2::Chosen() && FPackageName::DoesPackageExist(Own) ? Own : FString(TEXT("/Game/Art/Ships/V7/Wyvern/Refit/M_WyvernCanopy"));
	if (!bUse || !FPackageName::DoesPackageExist(Package)) { return nullptr; }
	return LoadObject<UMaterialInterface>(nullptr,*(Package+TEXT(".")+FPackageName::GetShortName(Package)));
}

bool FSpaceWyvernGlass::Install(const UMaterialInstanceDynamic& Lens, TFunctionRef<UStaticMeshComponent*(const TCHAR*)> Mount)
{
	// The two switches and the gauges need the matching coating. A partial
	// cook keeps all six legacy controls and the weather film working.
	static const bool bInstall = !FParse::Param(FCommandLine::Get(),TEXT("NoWyvernShade"));
	FLinearColor Existing;
	if (!bInstall || !Lens.GetVectorParameterValue(FMaterialParameterInfo(TEXT("Visor")),Existing)) { return false; }
	static const TCHAR* const Name[Count] = {
		TEXT("eyebrow"), TEXT("witness"), TEXT("witness"), TEXT("tint"), TEXT("demist")
	};
	for (int32 Id=0; Id<Count; ++Id)
	{
		auto* Part = Mount(Name[Id]);
		if (!Part) { Remove(); return false; }
		Fittings[Id] = Part;
		Part->SetCastShadow(false);
		Part->bAffectDynamicIndirectLighting = false;
		Part->bAffectDistanceFieldLighting = false;
		const FName Slot(Id==Frame ? TEXT("MI_Wyv_Lamp") : TEXT("MI_Wyv_Cool"));
		for (int32 I=0; I<Part->GetNumMaterials(); ++I)
		{
			if (Part->GetMaterial(I) && Part->GetMaterial(I)->GetFName()==Slot)
			{
				Lamps[Id] = Part->CreateDynamicMaterialInstance(I);
				break;
			}
		}
		if (!Lamps[Id].IsValid()) { Remove(); return false; }
	}
	return true;
}

void FSpaceWyvernGlass::Remove()
{
	for (auto& Part : Fittings)
	{
		if (auto* Piece = Part.Get()) { Piece->DestroyComponent(); }
		Part.Reset();
	}
}

void FSpaceWyvernGlass::Gauges(const ASpaceShip& Ship)
{
	const bool bRed=Ship.CabinLightMode()==2;
	// Witnesses ride outboard in response to the actual deposited film and
	// retained heat. They still show the cooldown if power is interrupted.
	for (int32 I=Density; I<=Temperature; ++I)
	{
		if (auto* Marker = Fittings[I].Get())
		{
			const auto* Display=Ship.CockpitMfd(I==Density ? 0 : 1);
			if (!IsValid(Display)) { continue; }
			const double Stroke=I==Density ? Filter.Tint : Pane.Heat;
			const auto& Mount=Display->GetRelativeTransform();
			using FGlass = wyvern::helm::Glass;
			const double Out = FGlass::bLarge ? FGlass::OutCm : 0., Down = FGlass::bLarge ? FGlass::DownCm : 0.;
			const FVector At=Mount.TransformPosition(FVector(1.2,(I==Density ? 1. : -1.)*(1.5+13.9*Stroke-Out),12.4+Down));
			if (!Marker->GetRelativeLocation().Equals(At,.002))
			{
				Marker->SetRelativeLocationAndRotation(At,Mount.GetRotation());
			}
		}
	}
	const int32 Mode = !Air.Powered ? 0 : bRed ? 1 : 2;
	if (Lighting==Mode) { return; }
	Lighting = Mode;
	const auto Lamp = [this](EPart Id, const FLinearColor& Colour, float Strength)
	{
		if (auto* Source = Lamps[Id].Get())
		{
			Source->SetVectorParameterValue(TEXT("EmissiveColor"),Colour);
			Source->SetScalarParameterValue(TEXT("EmissiveStrength"),Air.Powered ? Strength : 0.f);
		}
	};
	Lamp(Frame,bRed ? FLinearColor(1.f,.236f,.091f) : FLinearColor(.657f,.839f,1.f),bRed ? 420.f : 1185.f);
	Lamp(Density,{.1f,.762f,1.f},bRed ? 740.f : 2430.f);
	Lamp(Temperature,{1.f,.304f,.052f},bRed ? 840.f : 2580.f);
}

void FSpaceWyvernGlass::Sample(const ASpaceShip& Ship, const FVector& Place, const FVector& Up, double Dt)
{
	APlanetActor* Body = Ship.Body();
	SampleTime -= Dt;
	if (Body && Body==LastBody.Get() && SampleTime>0. && FVector::DistSquared(Place,SampleAt)<4200.*4200.)
	{
		return;
	}
	SampleAt = Place;
	LastBody = Body;
	SampleTime = Ship.IsLanded() ? .29 : .124;
	Air = {};
	Wind = FVector::ZeroVector;
	Cloud = 0.;
	if (!Body) { return; }

	const planet::Weather Weather = Body->WeatherAt(Place);
	Cloud = Weather.cloud;
	Wind = PlanetUnreal::Direction(Weather.windMps);
	Air.Column = Weather.column;
	Air.Shower = Weather.shower;
	Air.Solid = Weather.snowFraction;

	// A station roof or hangar lip above the cabin should interrupt the
	// shower, while the water already on the pane drains at its own rate.
	if ((Air.Shower>.0001 || HasFrame()) && (Ship.IsLanded() || Ship.SpeedMps()<38.) && Ship.GetWorld())
	{
		FCollisionQueryParams Query(SCENE_QUERY_STAT(WyvernRainShadow),false,&Ship);
		Air.Covered = Ship.GetWorld()->LineTraceTestByChannel(Place,Place+Up*4800.,ECC_Visibility,Query);
	}
}

void FSpaceWyvernGlass::Tick(const ASpaceShip& Ship, UMaterialInstanceDynamic& Lens, double Dt, bool bInside)
{
	const FTransform& Pose = Ship.GetActorTransform();
	const FVector Place = Pose.TransformPosition(FVector(761.,0.,225.));
	const FVector Up = Ship.Body() ? Ship.Body()->UpAt(Place) : FVector::UpVector;
	Sample(Ship,Place,Up,Dt);
	const FVector Vertical = Pose.InverseTransformVectorNoScale(Up);
	Air.Vertical = CanopyLocal(Vertical);
	Air.Wind = CanopyLocal(Pose.InverseTransformVectorNoScale(Wind-Ship.Velocity()*.01));
	Air.Powered = Ship.IsPowerPlantOnline() && !Ship.IsWrecked();
	Pane.Tick(Dt,Air);

	const auto* Realm = Ship.GetWorld() ? Ship.GetWorld()->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	if (Ship.HasPilot() && Ship.GetWorld())
	{
		// A cinematic or remote camera can be outside looking at a seated
		// pilot. The MFD viewer remains the pilot, the glass follows the lens.
		const auto* Viewer = Ship.GetWorld()->GetFirstPlayerController();
		if (Viewer && Viewer->PlayerCameraManager && Viewer->GetViewTarget()!=&Ship)
		{
			bInside = Ship.IsInCabin(Ship.RidingLens(Viewer->PlayerCameraManager->GetCameraLocation()));
		}
	}
	const FVector Sun = Realm ? PlanetUnreal::Direction(planet::normalized(Realm->SunPlace()-PlanetUnreal::ToPlanetPosition(Place))) : Up;
	const FVector ToSun = Pose.InverseTransformVectorNoScale(Sun);
	const double Elevation = Up.Dot(Sun);
	const double Day = FMath::SmoothStep(-.13,.32,Elevation)*(.57+.43*FMath::Max(.0,Elevation));
	const auto Send = [this,&Lens](int32 Id, FName Name, const FVector& Value)
	{
		const uint32 Mask = 1u << Id;
		if ((Sent & Mask)==0 || !Cached[Id].Equals(Value,.000002))
		{
			Sent |= Mask;
			Cached[Id] = Value;
			Lens.SetVectorParameterValue(Name,FLinearColor(Value));
		}
	};
	Send(0,TEXT("AxisX"),Ship.GetActorForwardVector());
	Send(1,TEXT("AxisZ"),Ship.GetActorUpVector());
	Send(2,TEXT("SkyUp"),Vertical);
	Send(3,TEXT("Sun"),ToSun);
	Send(4,TEXT("Sky"),FVector(Air.Column,Cloud,Day));
	Send(5,TEXT("Cabin"),FVector(bInside?1.:0.,Air.Powered?1.:0.,Ship.CabinLightMode()==2?1.:0.));
	const double Visibility = FMath::Clamp(CanopyWeather.GetValueOnGameThread(),0.f,1.f);
	Send(6,TEXT("Film"),FVector(Pane.Water*Visibility,Pane.Rime*Visibility,Pane.Heat));
	if (Visibility>0. && Pane.Water>0.)
	{
		Send(7,TEXT("Track"),CanopyMotion(Pane.Track));
		Send(8,TEXT("Flow"),CanopyMotion(Pane.Flow));
	}
	if (!bInside || HasFrame())
	{
		const APlanetActor* World = Ship.Body();
		const double RangeM = World ? FVector::Dist(Place,World->GetActorLocation())*.01 : 0.;
		const double Radius = World ? FMath::Clamp(World->Terrain().radiusM()/FMath::Max(RangeM,1.),0.,1.) : 0.;
		const double Drop = FMath::Sqrt(FMath::Max(0.,1.-Radius*Radius));
		if (HasFrame())
		{
			Filter.Tick(Dt,Air,CanopyLocal(ToSun),Drop,Cloud);
			Gauges(Ship);
			Send(12,TEXT("Visor"),FVector(Filter.Tint,Filter.Beam,1.));
		}
		if (bInside) { return; }
		if (World && CanopyOptics.GetValueOnGameThread()>0)
		{
			// Use the cockpit's actual height. The shell reflects a much
			// smaller disc in orbit than it does over the landing ground.
			const auto& Skin = World->Visual();
			Send(9,TEXT("Limb"),FVector(Drop,Radius,Skin.SkyAtmoStrength));
			Send(10,TEXT("BodyTint"),FVector(Skin.SkyTint));
			Send(11,TEXT("Vapour"),FVector(Skin.SkyAtmoTint));
		}
		else { Send(9,TEXT("Limb"),FVector(1.,0.,0.)); }
	}
}
