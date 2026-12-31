#include "SpaceWyvernCabin.h"
#include "SpaceCourierRack.h"

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "SpaceCanopyLight.h"
#include "SpaceCharacter.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceGameMode.h"
#include "SpaceMechAudio.h"
#include "SpacePaint.h"
#include "SpaceSeatLevel.h"
#include "SpaceShip.h"
#include "SpaceSite.h"
#include "SpaceWyvernDeckLight.h"
#include "SpaceWyvernFitter.h"
#include "SpaceWyvernSecond.h"
#include "SpaceWyvernWorkLight.h"

namespace
{
	using namespace wyvern::cabin;

	planet::Vec3d CabinLocal(const FVector& P) { return {P.X, P.Y, P.Z}; }
	FVector InCabin(const planet::Vec3d& P) { return FVector(P.x, P.y, P.z); }

	UMaterialInstanceDynamic* CabinEmitter(UStaticMeshComponent* Piece, const FName Base)
	{
		for (int32 i = 0; i < Piece->GetNumMaterials(); ++i)
		{
			const UMaterialInterface* Material = Piece->GetMaterial(i);
			if (Material && Material->GetFName() == Base)
			{
				return Piece->CreateDynamicMaterialInstance(i);
			}
		}
		return nullptr;
	}

	Freight FreightFamily(const int32 Good)
	{
		if (Good < 0 || Good == static_cast<int32>(ESpaceGood::Luxuries)) { return Freight::Supply; }
		const auto Which = static_cast<ESpaceGood>(Good);
		return Which == ESpaceGood::Produce || Which == ESpaceGood::Medicine || Which == ESpaceGood::Water
			? Freight::Cold : Freight::Dry;
	}

	const TCHAR* CargoTag(const Freight Which)
	{
		switch (Which)
		{
		case Freight::Dry: return TEXT("Dry freight");
		case Freight::Cold: return TEXT("Cold storage");
		case Freight::Supply: return TEXT("Supplies");
		default: return TEXT("Empty");
		}
	}

	// The patch of pad under the hull that stands for all the sunlit ground around it, in cm.
	constexpr float BellyWide = 1250.f, BellyLong = 1700.f;
	constexpr float PodWide = 520.f, PodLong = 980.f;
	const FLinearColor WarmReading(1.f, .61f, .282f), BedsideWarm(1.f, .66f, .36f); // (The one warm lamp in her plain rooms: somebody sleeps here.)
	const FLinearColor TaskColour(.405f, .823f, 1.f);
}

int32 FSpaceWyvernCabin::FixtureCount() const
{
	return bPools ? static_cast<int32>(wyvern2::Calm() ? wyvern::deck::Count : wyvern::deck::Feet) : 0;
}

UPointLightComponent* FSpaceWyvernCabin::MountFixture(int32 Index, float& Lumens, FLinearColor& Color)
{
	const auto& Rig = wyvern::deck::Strip[Index];
	USpotLightComponent* Spot = Rig.OuterDeg > 0.f ? NewObject<USpotLightComponent>(Ship.Get()) : nullptr;
	UPointLightComponent* Emitter = Spot ? Spot : NewObject<UPointLightComponent>(Ship.Get());
	Emitter->SetupAttachment(Ship->GetRootComponent());
	Emitter->SetMobility(EComponentMobility::Movable);
	Emitter->SetRelativeLocation(InCabin(Rig.At));
	if (Spot)
	{
		Spot->SetRelativeRotation(InCabin(Rig.Target-Rig.At).Rotation());
		const bool bBroad = wyvern2::Calm() && Index < wyvern::deck::Pilot;
		Spot->SetOuterConeAngle(bBroad ? wyvern::deck::CalmOuterDeg : Rig.OuterDeg);
		Spot->SetInnerConeAngle(bBroad ? wyvern::deck::CalmInnerDeg : Rig.InnerDeg);
		if (Index == wyvern::deck::Berth)
		{
			BerthKey = Spot;
			Spot->ContactShadowLengthInWS = true;
			Spot->ContactShadowLength = 6.f;
			Spot->ContactShadowCastingIntensity = .54f;
		}
	}
	const bool bCalm = wyvern2::Calm();
	const planet::Vec3d& Tint = bCalm ? wyvern::deck::CalmTint : Rig.Tint;
	Lumens = Rig.Lumens*(bCalm ? wyvern::deck::CalmGain[Index] : 1.f);
	Color = FLinearColor(static_cast<float>(Tint.x),static_cast<float>(Tint.y),static_cast<float>(Tint.z));
	Emitter->SetIntensityUnits(ELightUnits::Lumens);
	Emitter->SetIntensity(Lumens);
	Emitter->SetLightColor(Color);
	Emitter->SetAttenuationRadius(Rig.ReachCm);
	Emitter->SetSourceRadius(Rig.RadiusCm);
	Emitter->SetIndirectLightingIntensity(Rig.Indirect);
	Emitter->SetSpecularScale(Rig.Specular);
	Emitter->SetVolumetricScatteringIntensity(0.f);
	Emitter->SetAffectTranslucentLighting(false);
	Emitter->SetCastShadows(false);
	Emitter->MaxDrawDistance = Index == wyvern::deck::Pilot ? 8900.f : 3850.f;
	Emitter->MaxDistanceFadeRange = 1460.f;
	Emitter->RegisterComponent();
	return Emitter;
}

ASpaceGameMode* FSpaceWyvernCabin::Game() const
{
	const ASpaceShip* Home = Ship.Get();
	UWorld* World = Home ? Home->GetWorld() : nullptr;
	ASpaceGameMode* Mode = World ? World->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	return Mode && Mode->PlayerShip() == Home ? Mode : nullptr;
}

bool FSpaceWyvernCabin::Install(ASpaceShip& Owner, UStaticMeshComponent* Parent,
	TFunctionRef<UStaticMesh*(const TCHAR*)> Load)
{
	static const bool bOriginal = FParse::Param(FCommandLine::Get(), TEXT("NoWyvernHab"));
	static const bool bUniform = FParse::Param(FCommandLine::Get(), TEXT("NoWyvernPools"));
	UStaticMesh* Fitted = bOriginal ? nullptr : Load(TEXT("hab"));
	UStaticMesh* KitTray = Fitted ? Load(TEXT("kit_drawer")) : nullptr;
	UStaticMesh* StoresTray = Fitted ? Load(TEXT("stores_drawer")) : nullptr;
	const bool bFitted = Fitted && KitTray && StoresTray;
	bPools = bFitted && !bUniform;
	UStaticMesh* Main = bFitted ? Fitted : Load(TEXT("cabin"));
	if (!Main || !Parent || !Parent->GetStaticMesh()) { return false; }
	UStaticMesh* Leaf = Load(TEXT("shade"));
	UStaticMesh* Worktop = Load(TEXT("desk"));
	const TCHAR* Names[Families] = {TEXT("case"), TEXT("cell"), TEXT("satchel")};
	for (int32 i = 0; i < Families; ++i)
	{
		CaseAssets[i].Reset(Load(Names[i]));
		if (!CaseAssets[i].IsValid()) { return false; }
	}
	const TCHAR* Loose[] = {TEXT("stow_case"), TEXT("stow_roll"), TEXT("stow_cans")};
	for (int32 i = 0; i < UE_ARRAY_COUNT(Loose) && wyvern2::Calm(); ++i)
	{
		const FString Path = FString(wyvern2::Third)+Loose[i];
		if (FPackageName::DoesPackageExist(Path)) { Sundries[i].Reset(LoadObject<UStaticMesh>(nullptr, *(Path+TEXT(".")+FPackageName::GetShortName(Path)))); }
	}
	if (!Leaf || !Worktop) { return false; }
	Ship = &Owner;
	const auto Mount = [this, Parent](USceneComponent* Piece, const FVector& At)
	{
		Parts.Add(Piece);
		Piece->SetupAttachment(Parent);
		Piece->SetMobility(EComponentMobility::Movable);
		Piece->SetCanEverAffectNavigation(false);
		Piece->SetRelativeLocation(At);
	};
	const auto Model = [&Owner, &Mount](UStaticMesh* Asset, const FVector& At)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(&Owner);
		Mount(Mesh, At);
		Mesh->SetStaticMesh(Asset);
		wyvern2::Inside(Mesh);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->RegisterComponent();
		return Mesh;
	};
	const auto Blocker = [&Owner, &Mount](const FVector& At, const FVector& Extent, const bool bSolid = true)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(&Owner);
		Mount(Box, At);
		Box->SetGenerateOverlapEvents(false);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		Box->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		if (bSolid) { Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block); }
		Box->CanCharacterStepUpOn = ECB_No;
		Box->SetBoxExtent(Extent, false);
		Box->RegisterComponent();
		return Box;
	};
	UStaticMeshComponent* Furnishings = Model(Main, FVector::ZeroVector);
	Courier = MakeShared<FSpaceCourierRack>();
	if (!Courier->Install(Owner,Load,Model)) { Courier.Reset(); }
	const FName Bulbs[] = {TEXT("MI_Wyv_Lamp"), TEXT("MI_Wyv_Cool"), TEXT("MI_Wyv_Drive"),
		TEXT("MI_Wyv_Lock"), TEXT("MI_Wyv_Amber")};
	static_assert(UE_ARRAY_COUNT(Bulbs) == static_cast<int32>(ELamp::Count));
	for (int32 i = 0; i < static_cast<int32>(ELamp::Count); ++i)
	{
		Lamps[i] = CabinEmitter(Furnishings, Bulbs[i]);
	}
	if (UMaterialInstanceDynamic* Reading = Lamps[static_cast<int32>(ELamp::Reading)].Get())
	{
		Reading->SetVectorParameterValue(TEXT("EmissiveColor"), wyvern2::Calm() ? BedsideWarm : WarmReading);
	}
	if (UMaterialInstanceDynamic* Amber = wyvern2::Calm() ? Lamps[static_cast<int32>(ELamp::Count)-1].Get() : nullptr)
	{
		Amber->SetVectorParameterValue(TEXT("EmissiveColor"), wyvern2::WarmWhite);
		if (UMaterialInstanceDynamic* Cool = Lamps[static_cast<int32>(ELamp::Cool)].Get()) { Cool->SetVectorParameterValue(TEXT("EmissiveColor"), wyvern2::WarmWhite); }
	}
	Blocker(FVector(-338.,-89.,62.5), FVector(136.5,26.,62.5));
	// The original simplified hull lets the camera and capsule overlap the
	// front of the berth and bench. Keep the interactive displays exposed.
	Blocker(FVector(255.,114.,106.), FVector(100.,17.,105.), false);
	Blocker(FVector(DeskX,119.,91.), FVector(47.,13.,90.), false);
	if (bFitted)
	{
		// The climate reader folds out over the walkway at the junction
		// box angle. Leave its front face visible to the interaction ray.
		UBoxComponent* Bezel = Blocker(FVector(190.,91.,122.),FVector(22.,4.7,26.),false);
		Bezel->SetRelativeRotation(FRotator(0.,-32.,0.));
		Drawers[0] = Model(KitTray,InCabin(DrawerCentre(0,0.)));
		Drawers[1] = Model(StoresTray,InCabin(DrawerCentre(1,0.)));
		DrawerBlock = Blocker(InCabin(DrawerCentre(0,0.)),FVector(37.,14.2,7.5),false);
		DrawerBlock->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	for (int32 i = 0; i < CaseCount; ++i)
	{
		Cases[i] = Model(LooseIn(i), FVector(ShelfX(i), -90.8, ShelfZ(i)));
	}
	for (auto& Panel : Leaves) { Panel = Model(Leaf, FVector::ZeroVector); }
	MoveBerth();
	DeskMesh = Model(Worktop, FVector(DeskX, DeskY, DeskZ));
	DeskBlock = Blocker(FVector(DeskX, 86., 78.), FVector(42., 21., 11.));
	MoveDesk();

	const auto MakeLamp = [&Owner, &Mount](const FVector& At, const FLinearColor& Light, float Lumens, float Radius)
	{
		UPointLightComponent* Lamp = NewObject<UPointLightComponent>(&Owner);
		Mount(Lamp, At);
		Lamp->SetIntensityUnits(ELightUnits::Lumens);
		Lamp->SetIntensity(Lumens);
		Lamp->SetLightColor(Light);
		Lamp->SetAttenuationRadius(Radius);
		Lamp->SetSourceRadius(8.f);
		Lamp->SetCastShadows(false);
		Lamp->SetVisibility(false);
		Lamp->MaxDrawDistance = 1200.f;
		Lamp->RegisterComponent();
		return Lamp;
	};
	BerthLight = MakeLamp(FVector(300., 141., 133.), wyvern2::Calm() ? BedsideWarm : WarmReading, bPools ? (wyvern2::Calm() ? 14000.f : 7210.f) : bFitted ? 12450.f : 21500.f, 121.f);
	if (bFitted) { BerthLight->SetSpecularScale(.31f); }
	const auto Downlight = [&Owner, &Mount](const FVector& At, const FVector& Direction, float Radius,
		float Width, float CoreDeg, float ConeDeg, float Distance)
	{
		auto* Lamp = NewObject<USpotLightComponent>(&Owner);
		Mount(Lamp, At);
		Lamp->SetRelativeRotation(Direction.Rotation());
		Lamp->SetIntensityUnits(ELightUnits::Lumens);
		Lamp->SetAttenuationRadius(Radius);
		Lamp->SetSourceRadius(Width);
		Lamp->SetOuterConeAngle(ConeDeg);
		Lamp->SetInnerConeAngle(CoreDeg);
		Lamp->SetCastShadows(false);
		Lamp->SetVisibility(false);
		Lamp->MaxDrawDistance = Distance;
		Lamp->RegisterComponent();
		return Lamp;
	};
	// Aim the cargo task light at the latches and the extending field
	// kit. Keep its blue spill off the pale paint on the opposite wall.
	if (bPools)
	{
		TaskLight = Downlight(FVector(-334.,-42.,217.),FVector(-.02,-.36,-1.51),219.f,16.f,28.f,57.f,1200.f);
		TaskLight->SetLightColor(wyvern2::Calm() ? FLinearColor(1.f,.90f,.78f) : TaskColour);
		TaskLight->SetIntensity(7350.f);
		TaskLight->SetSpecularScale(.29f);
	}
	else
	{
		TaskLight = MakeLamp(FVector(-334., -42., 217.), TaskColour, 21800.f, 199.f);
		TaskLight->SetSourceRadius(19.f);
		TaskLight->SetSpecularScale(.37f);
	}
	// The pair of loading lamps are on one crossbar directly over the
	// ramp hinge. A single broad cone leaves the approach legible at dusk.
	DoorLamp = Downlight(FVector(-788.,0.,268.),FVector(-.59,0.,-.807),815.f,32.f,17.f,46.f,6100.f);
	DoorLamp->SetLightColor(FLinearColor(1.f,.736f,.472f));
	DoorLamp->SetIntensity(246000.f);
	// The apron cone faces aft, away from the tail number. A small return
	// underneath the same loading rail washes the plate and seals.
	RegistryLamp = Downlight(FVector(-775.,0.,255.),FVector(.82,0.,-.572),167.f,16.f,24.f,54.f,1900.f);
	RegistryLamp->SetLightColor(FLinearColor(.71f,.87f,1.f));
	RegistryLamp->SetSpecularScale(.32f);
	RegistryLamp->MaxDistanceFadeRange = 580.f;
	// Broaden the existing fill to include the gauges on the header rail
	// and the gloved hand at either windscreen control. Keep the source
	// aft of the gauges, aimed away from the pilot and the navigator.
	HelmLamp = bPools
		? Downlight(FVector(704.,0.,139.),FVector(1.,0.,-.29),122.f,14.f,44.f,77.f,1700.f)
		: Downlight(FVector(704.,0.,119.),FVector(1.,0.,-.57),98.f,9.f,38.f,70.f,1700.f);
	if (bPools) { HelmLamp->SetSpecularScale(.27f); }
	for (int32 Side = 0; Side < 2; ++Side)
	{
		auto* Lamp = MakeLamp(FVector(752., Side ? 98. : -98., 85.), FLinearColor(1.f,.83f,.62f), 900.f, 92.f);
		Lamp->SetSourceRadius(3.f);
		Lamp->SetSourceLength(52.f);
		Lamp->SetRelativeRotation(FRotationMatrix::MakeFromZ(FVector::RightVector).Rotator());
		Lamp->SetSpecularScale(.35f);
		Lamp->SetVolumetricScatteringIntensity(0.f);
		Lamp->SetAffectTranslucentLighting(false);
		KneeLamps[Side] = Lamp;
	}
	if (!FParse::Param(FCommandLine::Get(),TEXT("NoCanopyLight")))
	{
		// Just inside the windscreen, facing aft and down over the panel
		// hood. The displays sit below its horizon and stay free of glare.
		auto* Glass = NewObject<URectLightComponent>(&Owner);
		Mount(Glass,FVector(842.,0.,186.));
		Glass->SetRelativeRotation(FVector(-1.,0.,-.42).Rotation());
		Glass->SetIntensityUnits(ELightUnits::Lumens);
		Glass->SetIntensity(0.f);
		Glass->SetSourceWidth(168.f);
		Glass->SetSourceHeight(74.f);
		Glass->SetBarnDoorAngle(88.f);
		Glass->SetAttenuationRadius(460.f);
		Glass->SetSpecularScale(.22f);
		Glass->SetIndirectLightingIntensity(.7f);
		Glass->SetVolumetricScatteringIntensity(0.f);
		Glass->SetAffectTranslucentLighting(false);
		Glass->SetCastShadows(false);
		Glass->SetVisibility(false);
		Glass->MaxDrawDistance = 2600.f;
		Glass->MaxDistanceFadeRange = 800.f;
		Glass->RegisterComponent();
		Canopy = Glass;
		if (!FParse::Param(FCommandLine::Get(),TEXT("PriorCanopyLight")))
		{
			// What the floor and the side consoles send back: without it the bulkhead behind the
			// seats is black while the coaming is in full sun. Low, wide and with next to no highlight.
			// It comes from every surface at once, so it has no hot spot: its strength is in lux and
			// fades evenly to the edge of its reach. (Outer faces of the hull look away from it.)
			auto* Floor = NewObject<UPointLightComponent>(&Owner);
			Mount(Floor,FVector(656.,4.,112.));
			Floor->bUseInverseSquaredFalloff = false;
			Floor->LightFalloffExponent = 1.6f;
			Floor->SetIntensityUnits(ELightUnits::Unitless);
			Floor->SetIntensity(0.f);
			Floor->SetSourceRadius(34.f);
			Floor->SetSoftSourceRadius(60.f);
			Floor->SetAttenuationRadius(345.f);
			Floor->SetSpecularScale(.06f);
			Floor->SetIndirectLightingIntensity(.5f);
			Floor->SetVolumetricScatteringIntensity(0.f);
			Floor->SetAffectTranslucentLighting(false);
			Floor->SetCastShadows(false);
			Floor->SetVisibility(false);
			Floor->MaxDrawDistance = 1500.f;
			Floor->MaxDistanceFadeRange = 500.f;
			Floor->RegisterComponent();
			Bounce = Floor;
		}
	}
	if (!FParse::Param(FCommandLine::Get(),TEXT("PriorHoldLight")))
	{
		// The hold with the ramp down. Its lamps are set for a closed ship: against a sunlit pad the way
		// in was a black hole. A tall soft source in the opening faces in, and an even fill stands for
		// the light that the deck and the racks pass on, dying away towards the inner door.
		auto* Opening = NewObject<URectLightComponent>(&Owner);
		Mount(Opening,FVector(-742.,0.,141.));
		Opening->SetRelativeRotation(FVector(1.,0.,-.13).Rotation());
		Opening->SetIntensityUnits(ELightUnits::Lumens);
		Opening->SetIntensity(0.f);
		Opening->SetSourceWidth(196.f);
		Opening->SetSourceHeight(178.f);
		Opening->SetBarnDoorAngle(88.f);
		Opening->SetAttenuationRadius(640.f);
		Opening->SetSpecularScale(.24f);
		Opening->SetIndirectLightingIntensity(.7f);
		Doorway = Opening;
		auto* Fill = NewObject<UPointLightComponent>(&Owner);
		// (It has to reach the inner door at -146: a hold that fades to black looks like a hole.)
		Mount(Fill,FVector(-500.,0.,134.));
		Fill->bUseInverseSquaredFalloff = false;
		Fill->LightFalloffExponent = 1.15f;
		Fill->SetIntensityUnits(ELightUnits::Unitless);
		Fill->SetIntensity(0.f);
		Fill->SetSourceRadius(40.f);
		Fill->SetSoftSourceRadius(70.f);
		Fill->SetAttenuationRadius(560.f);
		Fill->SetSpecularScale(.06f);
		Fill->SetIndirectLightingIntensity(.5f);
		HoldBounce = Fill;
		for (ULocalLightComponent* Light : {static_cast<ULocalLightComponent*>(Opening), static_cast<ULocalLightComponent*>(Fill)})
		{
			Light->SetVolumetricScatteringIntensity(0.f);
			Light->SetAffectTranslucentLighting(false);
			Light->SetCastShadows(false);
			Light->SetVisibility(false);
			Light->MaxDrawDistance = 5200.f;
			Light->MaxDistanceFadeRange = 1400.f;
			Light->RegisterComponent();
		}
	}
	if (!FParse::Param(FCommandLine::Get(),TEXT("PriorBellyLight")))
	{
		// It lies on the pad and shines up, so it meets only what faces the ground.
		for (int32 Which = 0; Which < 3; ++Which)
		{
			auto* Pad = NewObject<URectLightComponent>(&Owner);
			Mount(Pad,Which == 0 ? FVector(-60.,0.,-138.) : FVector(-560.,Which == 1 ? -520. : 520.,-138.));
			Pad->SetRelativeRotation(FRotationMatrix::MakeFromXZ(FVector::UpVector,FVector::ForwardVector).Rotator());
			Pad->SetIntensityUnits(ELightUnits::Lumens);
			Pad->SetIntensity(0.f);
			Pad->SetSourceWidth(Which == 0 ? BellyWide : PodWide);
			Pad->SetSourceHeight(Which == 0 ? BellyLong : PodLong);
			Pad->SetBarnDoorAngle(88.f);
			Pad->SetAttenuationRadius(520.f);
			Pad->SetSpecularScale(.1f);
			Pad->SetIndirectLightingIntensity(0.f);
			Pad->SetVolumetricScatteringIntensity(0.f);
			Pad->SetAffectTranslucentLighting(false);
			Pad->SetCastShadows(false);
			Pad->SetVisibility(false);
			Pad->MaxDrawDistance = 9000.f;
			Pad->MaxDistanceFadeRange = 2500.f;
			Pad->RegisterComponent();
			if (Which == 0) { BellyBounce = Pad; } else { PodBounce[Which-1] = Pad; }
		}
	}
	if (!FParse::Param(FCommandLine::Get(),TEXT("PriorRampLamps")))
	{
		// The upright strips each side of the ramp glowed without lighting anything: the stern around them was black.
		for (int32 i = 0; i < 2; ++i)
		{
			auto* Strip = NewObject<UPointLightComponent>(&Owner);
			Mount(Strip,FVector(-812.,i ? 188. : -188.,138.));
			Strip->SetIntensityUnits(ELightUnits::Lumens);
			Strip->SetIntensity(0.f);
			Strip->SetSourceRadius(6.f);
			Strip->SetSourceLength(95.f);
			Strip->SetSoftSourceRadius(24.f);
			Strip->SetRelativeRotation(FRotator(90.,0.,0.));
			Strip->SetAttenuationRadius(430.f);
			Strip->SetLightColor(FLinearColor(1.f,.86f,.66f));
			Strip->SetSpecularScale(.15f);
			Strip->SetIndirectLightingIntensity(.4f);
			Strip->SetVolumetricScatteringIntensity(0.f);
			Strip->SetAffectTranslucentLighting(false);
			Strip->SetCastShadows(false);
			Strip->SetVisibility(false);
			Strip->MaxDrawDistance = 7000.f;
			Strip->MaxDistanceFadeRange = 2000.f;
			Strip->RegisterComponent();
			RampLamps[i] = Strip;
		}
		// Over the ramp head, looking in: by day the first metres of the hold were a black hole. It casts shadows, or it would shine through the deck onto the pad.
		EntryLamp = Downlight(FVector(-750.,0.,230.),FVector(.8,0.,-.6),640.f,14.f,34.f,66.f,4500.f);
		EntryLamp->SetLightColor(FLinearColor(1.f,.93f,.84f));
		EntryLamp->SetSpecularScale(.3f);
		EntryLamp->SetVolumetricScatteringIntensity(0.f);
		EntryLamp->SetCastShadows(true);
	}
	if (bFitted)
	{
		DeskLamp = Downlight(FVector(57.3,106.,114.5),FVector(0.,-.17,-1.),78.f,13.f,32.f,64.f,720.f);
		DeskLamp->SetLightColor(FLinearColor(.631f,.875f,1.f));
		DeskLamp->SetIntensity(bPools ? 2400.f : 3680.f);
		DeskLamp->SetSpecularScale(.3f);
		BedLamp = Downlight(FVector(241.3,157.,146.5),FVector(0.,.08,-1.),128.f,16.f,29.f,59.f,740.f);
		BedLamp->SetLightColor(wyvern2::Calm() ? BedsideWarm : FLinearColor(1.f,.678f,.409f));
		BedLamp->SetIntensity(wyvern2::Calm() ? 24000.f : bPools ? 4870.f : 6710.f); // (Against the lamp over the passage, which is four times what it was.)
		BedLamp->SetSpecularScale(.22f);
		if (bPools)
		{
			UPointLightComponent* Task[] = {BerthLight.Get(), TaskLight.Get(), DeskLamp.Get(), BedLamp.Get(), HelmLamp.Get()};
			for (auto* Light : Task)
			{
				Light->SetIndirectLightingIntensity(.48f);
				Light->SetVolumetricScatteringIntensity(0.f);
				Light->SetAffectTranslucentLighting(false);
			}
		}
	}

	const TWeakPtr<FSpaceWyvernCabin> Weak = AsShared();
	const int32 DisplayCount = bFitted ? 3 : 2;
	for (int32 i = 0; i < DisplayCount; ++i)
	{
		const bool bEng = i == 1;
		const bool bWeather = i == 2;
		const FVector At = bWeather ? FVector(188.3315,88.4473,122.2)
			: bEng ? FVector(57.2, 113.4, 143.2) : FVector(-403.9,-94.5,163.4);
		const FVector Front = bWeather ? FVector(-.52991926,-.8480481,0.)
			: bEng ? FVector(0.,-1.,0.) : FVector(-.20791169, .9781476, 0.);
		const FVector2D Size = bWeather ? FVector2D(31.4,31.4)
			: bEng ? FVector2D(64., 40.) : FVector2D(67.2, 42.);
		auto* Screen = NewObject<USpaceDiegeticScreenComponent>(&Owner);
		Readers[i] = Screen;
		Mount(Screen, At);
		Screen->SetRelativeRotation(FRotationMatrix::MakeFromXZ(Front, FVector::UpVector).ToQuat());
		Screen->RegisterComponent();
		Screen->InitializeScreen(Size,bWeather ? FIntPoint(512,512) : FIntPoint(1024,640));
		Screen->ConfigureCustom([Weak, bEng, bWeather](const FSpacePaint* Paint, const FString& Hover, TArray<FSpaceScreenButton>& Buttons)
		{
			if (const auto Active = Weak.Pin())
			{
				if (bWeather) { Active->DrawBedside(Paint,Hover,Buttons); }
				else { Active->Draw(bEng, Paint, Hover, Buttons); }
			}
		});
	}
	UE_LOG(LogTemp, Log, TEXT("[Wyvern] Cabin active, parts=%d cases=%d screens=%d berth=4 fitted=%d"),
		Parts.Num(),CaseCount,DisplayCount,bFitted);
	return true;
}

void FSpaceWyvernCabin::RetireKit()
{
	if (Courier) { Courier->Remove(); Courier.Reset(); }
}

void FSpaceWyvernCabin::Remove()
{
	RetireKit();
	for (auto& Component : Parts)
	{
		if (USceneComponent* Piece = Component.Get()) { Piece->DestroyComponent(); }
	}
	Parts.Reset();
	Ship.Reset();
}

void FSpaceWyvernCabin::BuildIndicators(
	TFunctionRef<void(const FVector&, const FVector&, const FLinearColor&, bool)> Plate)
{
	// The generic installer projects a service panel from each machinery
	// centre. Here the wiring terminates at actual cabinet fronts. Keep the
	// visible status strip and the player's service target at one location.
	const FLinearColor Back(.009f,.017f,.024f);
	int32 Guns = 0;
	for (FSpaceBay& Bay : Ship->Machinery().Bays())
	{
		bool bRecessed = false;
		switch (Bay.Kind)
		{
		case ESpaceBay::PowerPlant:
		case ESpaceBay::Shield:
		case ESpaceBay::Cooler:
		case ESpaceBay::Avionics:
			Bay.PanelM = FVector(Bay.AtM.X+.229,-1.138,1.699);
			bRecessed = true;
			break;
		case ESpaceBay::Engine:
			Bay.PanelM = FVector(Bay.AtM.X < .54 ? .008 : 1.137,1.12,1.43);
			break;
		case ESpaceBay::LifeSupport:
			Bay.PanelM = FVector(3.731,1.14,1.635);
			bRecessed = true;
			break;
		case ESpaceBay::Capacitor:
			Bay.PanelM = FVector(-4.079,1.138,1.699);
			bRecessed = true;
			break;
		case ESpaceBay::Gun: // four small lights beside the capacitor's own, in the order the guns fire
			Bay.PanelM = FVector(-3.77+.1*Guns++,1.138,1.699);
			bRecessed = true;
			break;
		case ESpaceBay::JumpDrive:
			Bay.PanelM = FVector(-2.25,.913,1.428);
			bRecessed = true;
			break;
		case ESpaceBay::CargoRack: Bay.PanelM = FVector(-2.949,-1.114,1.535); break;
		case ESpaceBay::FuelTank: Bay.PanelM = FVector(-1.151,1.143,1.435); break;
		case ESpaceBay::Utility: Bay.PanelM = FVector(4.177,-1.128,.914); break;
		case ESpaceBay::Turret: Bay.PanelM = FVector(4.247,1.147,1.312); break;
		default: break;
		}
		const FVector Out(0., Bay.PanelM.Y < 0. ? 1. : -1., 0.);
		Bay.StandM = FVector(Bay.PanelM.X, -Out.Y*.51, 0.);
		if (!bRecessed)
		{
			// Support each rail-mounted light back to its bay or the outer skin.
			const double Depth = Bay.Kind == ESpaceBay::Turret ? .62 : Bay.Kind == ESpaceBay::CargoRack ? .39 : .19;
			Plate(Bay.PanelM - Out*(Depth*.5),FVector(.163,Depth,.106),Back,false);
		}
		const FVector Lens = Bay.Kind == ESpaceBay::Gun ? FVector(.066,.006,.008) : bRecessed ? FVector(.195,.006,.008) : FVector(.104,.012,.023);
		Plate(Bay.PanelM + Out*.004,Lens,FLinearColor::Black,true);
	}

	// Route duplicate junction points onto separate catches in the four
	// open fuse boxes. Even neighbouring faults now have distinct aim points.
	int32 Cells[4] = {};
	const FVector Boxes[] = {FVector(-1.26,-.981,1.192), FVector(1.48,.987,1.255),
		FVector(-5.55,-.995,1.264), FVector(-5.55,.995,1.264)};
	for (FSpaceConduit& Line : Ship->Machinery().Conduits())
	{
		int32 Slot = Line.JunctionM.Z < 2. ? (Line.JunctionM.Y < 0. ? 0 : 1)
			: Line.StandM.X < 0. ? (Line.StandM.Y < 0. ? 2 : 3) : (Line.StandM.Y < 0. ? 0 : 1);
		if (Cells[Slot] >= 6)
		{
			for (int32 i = 0; i < 4; ++i) { if (Cells[i] < Cells[Slot]) { Slot = i; } }
		}
		const int32 Cell = Cells[Slot]++;
		Line.JunctionM = Boxes[Slot] + FVector(Cell%2 ? .112 : -.112,0.,.102-(Cell/2)*.102);
		Line.StandM = FVector(Boxes[Slot].X, Boxes[Slot].Y < 0. ? -.41 : .41,0.);
		Plate(Line.JunctionM,FVector(.041,.069,.019),FLinearColor::Black,true);
	}
}

USpaceDiegeticScreenComponent* FSpaceWyvernCabin::Reader(const bool bEngineering) const
{
	return Readers[bEngineering ? 1 : 0].Get();
}

USpaceDiegeticScreenComponent* FSpaceWyvernCabin::Bedside() const
{
	return Readers[2].Get();
}

UStaticMesh* FSpaceWyvernCabin::LooseIn(const int32 Bay) const
{
	return Sundries[(Bay+Bay/3)%UE_ARRAY_COUNT(Sundries)].Get();
}

int32 FSpaceWyvernCabin::CasesLoaded() const
{
	int32 Count = 0;
	for (int32 i = 0; i < CaseCount; ++i)
	{
		if (Arrangement[i] != Freight::Empty && Cases[i].IsValid() && Cases[i]->GetStaticMesh()) { ++Count; }
	}
	return Count;
}

void FSpaceWyvernCabin::MoveBerth()
{
	for (int32 i = 0; i < LeafCount; ++i)
	{
		if (UStaticMeshComponent* Piece = Leaves[i].Get())
		{
			Piece->SetRelativeLocation(InCabin(ShadeCentre(i, Shade.Ease())));
		}
	}
}

FVector FSpaceWyvernCabin::BenchStandM() const { return FVector(DeskX*.01, Desk.Open && Desk.Fraction > .97 ? .47 : .27, 0.); }
FVector FSpaceWyvernCabin::BenchWorkM() { return FVector(DeskX*.01, (DeskY-27.)*.01, (DeskZ+1.6)*.01); }

void FSpaceWyvernCabin::KeepBench(const double Dt)
{
	BenchLookIn -= Dt;
	if (BenchLookIn > 0. || !Ship.IsValid()) { return; }
	BenchLookIn = .2;
	const FVector Bench(DeskX*.01, .27, 0.);
	bool bWanted = false, bClear = true;
	const auto InTheWay = [&](const FVector& FeetM, const double Radius) { return !DeskIsClear(CabinLocal(FeetM*100.), Radius); };
	for (TActorIterator<ASpaceNpc> It(Ship->GetWorld()); It; ++It)
	{
		if (It->ShipAboard() != Ship.Get() || !It->IsUpright()) { continue; }
		const FVector At = It->ShipPoint();
		const ASpaceNpc::FDuty& Doing = It->Duty();
		const bool bTheirs = Doing.Kind == ASpaceNpc::FDuty::EKind::Chore && !Doing.Tool.IsNone() && FVector::Dist2D(Doing.AtM, Bench) < .4;
		bWanted |= bTheirs && FVector::Dist2D(At, Bench) < (Desk.Open ? 1.3 : .55);
		bClear &= !InTheWay(At, Desk.Open ? 30. : 18.);
	}
	if (const ASpaceGameMode* Mode = Game())
	{
		const ASpaceCharacter* Captain = Mode->PlayerCharacter();
		if (Captain && Captain->IsAboard()) { bClear &= !InTheWay(Ship->ToShipM(Captain->GetActorLocation()), Captain->GetCapsuleComponent()->GetScaledCapsuleRadius()); }
	}
	if (!Desk.Open) { bCrewLowered = false; }
	const bool bPut = !Desk.Open && Desk.Fraction <= 0. && bWanted && bClear, bStow = Desk.Open && bCrewLowered && !bWanted && bClear;
	if (!bPut && !bStow) { return; }
	Desk.Open = bPut;
	bCrewLowered = bPut;
	MoveDesk();
	SpaceMechAudio::PlayOneShot(Ship->GetWorld(), ESpaceMechSound::ShipHydraulicActuate, Ship->FromShipM(FVector(.57,1.,.72)), .38f, bPut ? 1.42f : 1.67f);
}

void FSpaceWyvernCabin::MoveDesk()
{
	if (auto* Piece = DeskMesh.Get())
	{
		Piece->SetRelativeRotation(FQuat(FVector::ForwardVector, Desk.Ease() * UE_PI * .5));
	}
	if (auto* Box = DeskBlock.Get())
	{
		Box->SetCollisionEnabled(Desk.Open || Desk.Fraction > 0. ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
	}
}

void FSpaceWyvernCabin::MoveDrawer(const double Dt, const bool bPresent)
{
	if (ActiveDrawer == INDEX_NONE) { return; }
	ASpaceGameMode* Mode = bPresent ? Game() : nullptr;
	const ASpaceCharacter* Walker = Mode ? Mode->PlayerCharacter() : nullptr;
	const FVector Home = InCabin(DrawerCentre(ActiveDrawer,0.));
	const FVector Source = Ship->FromShipM(Home*.01);
	const bool bInReach = IsValid(Walker) && Walker->IsAboard() && !Walker->IsCarrying()
		&& FVector::DistSquared(Walker->InteractionHeadCm(),Source) < 246.*246.;
	const bool bMenu = Mode && ASpaceGameMode::IsMenuOpen(Mode);
	const bool bMenuChanged = bAwaitingDrawer ? bMenu : !bMenu;
	if (!bInReach || bMenuChanged)
	{
		// Walking away during unlatching, opening a different menu, or
		// leaving the stock page always returns the same locker to its rail.
		bAwaitingDrawer = false;
		if (LockerTravel.Open)
		{
			LockerTravel.Open = false;
			if (bPresent)
			{
				SpaceMechAudio::PlayOneShot(Ship->GetWorld(),ESpaceMechSound::DoorSlideClose,Source,.2f,1.79f);
			}
		}
	}
	if (LockerTravel.Step(Dt,.42))
	{
		Drawers[ActiveDrawer]->SetRelativeLocation(InCabin(DrawerCentre(ActiveDrawer,LockerTravel.Ease())));
		if (LockerTravel.Fraction <= 0.)
		{
			DrawerBlock->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ActiveDrawer = INDEX_NONE;
		}
		else if (LockerTravel.Fraction >= 1. && bAwaitingDrawer)
		{
			bAwaitingDrawer = false;
			SpaceMechAudio::PlayOneShot(Ship->GetWorld(),ESpaceMechSound::ElevatorLatch,Source,.21f,1.58f);
			Perform(EAction::Stow);
		}
	}
}

void FSpaceWyvernCabin::RefreshFreight(const ASpaceGameMode& Mode)
{
	const FSpaceEconomy& Book = Mode.Books();
	CapacityKg = Book.Hold().CapacityKg + Book.HeldForJobs()*1000.;
	Manifest.Reset();
	Cargo = {};
	for (const FSpaceJob* Job : Book.Taken())
	{
		if (!Job || Job->Kind != FSpaceJob::EKind::Haul || Job->Tonnes <= 0) { continue; }
		FLine& Line = Manifest.AddDefaulted_GetRef();
		Line.Name = FString(FSpaceEconomy::Good(Job->Good).Name).ToUpper();
		Line.Detail = TEXT("SEALED   /   ") + Mode.Places().Place(Job->To).Name.ToUpper();
		Line.Mass = Job->Tonnes*1000.;
		Line.Family = FreightFamily(static_cast<int32>(Job->Good));
		Line.bSealed = true;
		Cargo.Include(Line.Family, Line.Mass);
	}
	for (const FSpaceStack& Stack : Book.Hold().Stacks())
	{
		if (Stack.Count <= 0 || Stack.Type < 0 || Stack.Type >= SpaceItems::Num()) { continue; }
		const auto& Item = SpaceItems::Type(Stack.Type);
		FLine& Line = Manifest.AddDefaulted_GetRef();
		Line.Name = Item.Name.ToUpper();
		Line.Mass = Item.MassKg * Stack.Count;
		Line.Family = FreightFamily(Item.Good);
		Line.Detail = FString::Printf(TEXT("%s   /   %d %s"), *FString(CargoTag(Line.Family)).ToUpper(),
			Stack.Count, Item.Good >= 0 ? TEXT("T") : Stack.Count == 1 ? TEXT("ITEM") : TEXT("ITEMS"));
		Cargo.Include(Line.Family, Line.Mass);
	}
	CargoLine = FMath::Clamp(CargoLine, 0, FMath::Max(0, Manifest.Num()-1));
	const auto Next = Cargo.Arrange(CapacityKg);
	for (int32 i = 0; i < CaseCount; ++i)
	{
		if (Arrangement[i] == Next[i] || !Cases[i].IsValid()) { continue; }
		Lighting = INDEX_NONE;
		if (Selected == i) { Selected = INDEX_NONE; }
		UStaticMeshComponent* Unit = Cases[i].Get();
		Unit->EmptyOverrideMaterials();
		Locks[i].Reset();
		Chill[i].Reset();
		if (Next[i] == Freight::Empty)
		{
			Unit->SetStaticMesh(LooseIn(i));
			continue;
		}
		Unit->SetStaticMesh(CaseAssets[static_cast<int32>(Next[i])].Get());
		wyvern2::Inside(Unit);
		Locks[i] = CabinEmitter(Unit, TEXT("MI_Wyv_Lock"));
		Chill[i] = CabinEmitter(Unit, TEXT("MI_Wyv_Cool"));
	}
	Arrangement = Next;
}

bool FSpaceWyvernCabin::PanelIsLit() const
{
	return HelmLamp.IsValid() && HelmLamp->IsVisible();
}

bool FSpaceWyvernCabin::RampIsLit() const
{
	return DoorLamp.IsValid() && DoorLamp->IsVisible();
}

void FSpaceWyvernCabin::UpdateLighting(const bool bPowered, const bool bNear)
{
	const bool bRamp = !Ship->IsRampShut();
	const bool bNormal = Ship->CabinLightMode() == 1 && (!Ship->IsAlarmed() || wyvern2::Calm());
	const bool bBed = bPowered && bNormal && bReadingLight && Shade.Fraction > .1;
	const bool bBench = bPowered && bNormal && Desk.Fraction > .56;
	const bool bTask = bPowered && bNormal && bWorkLight;
	const bool bSelected = Selected >= 0 && ProjectSec > 0.;
	const bool bLoading = bPowered && !Ship->IsHidden() && Ship->RampState()>.24;
	if (auto* Plate = RegistryLamp.Get())
	{
		const float Flux = bPowered && Ship->IsLanded() && !Ship->IsHidden() && (bNormal || bLoading)
			? (bLoading ? 8100.f : 3200.f)*FSpaceSeatLevel::Afar()*FSpaceWyvernWorkLight::Gain() : 0.f;
		if (Plate->IsVisible()!=(Flux>0.f)) { Plate->SetVisibility(Flux>0.f); }
		if (Flux>0.f && Plate->Intensity!=Flux) { Plate->SetIntensity(Flux); }
	}
	const bool bInstruments = !Ship->IsHidden() && (Ship->HasPilot() || (bPowered && bNear));
	const bool bRed = Ship->CabinLightMode()==2 || (Ship->IsAlarmed() && !wyvern2::Calm());
	const int32 Mask = (bPowered ? 1 : 0) | (bNear ? 2 : 0) | (bRamp ? 4 : 0) | (bNormal ? 8 : 0)
		| (bBed ? 16 : 0) | (bTask ? 32 : 0) | (bSelected ? (Selected+1)*64 : 0)
		| (bLoading ? 512 : 0) | (bInstruments ? 1024 : 0) | (bRed ? 2048 : 0) | (bBench ? 4096 : 0)
		| (FSpaceSeatLevel::Step() << 13);	// (sixteen bits)
	if (Mask == Lighting) { return; }
	Lighting = Mask;
	const auto Set = [bPowered](const TWeakObjectPtr<UMaterialInstanceDynamic>& MID, const float Value)
	{
		if (UMaterialInstanceDynamic* Material = MID.Get())
		{
			Material->SetScalarParameterValue(TEXT("EmissiveStrength"), bPowered ? Value : 0.f);
		}
	};
	Set(Lamps[static_cast<int32>(ELamp::Walkway)], bNormal ? 413.f : .0f);
	Set(Lamps[static_cast<int32>(ELamp::Cool)], bNormal ? 386.f : 18.f);
	Set(Lamps[static_cast<int32>(ELamp::Reading)], bBed ? 1390.f : 0.f);
	Set(Lamps[static_cast<int32>(ELamp::Lock)], bRamp ? 0.f : 942.f);
	Set(Lamps[static_cast<int32>(ELamp::Amber)], bRamp ? 1360.f : 0.f);
	for (int32 i = 0; i < CaseCount; ++i)
	{
		Set(Locks[i], bSelected && Selected == i ? 2750.f : bNormal ? 391.f : 42.f);
		Set(Chill[i], bNormal ? 356.f : 23.f);
	}
	{
		const float Room = FSpaceSeatLevel::OneEye(*Ship) ? FSpaceSeatLevel::ShareInCabin() : FSpaceSeatLevel::Share(), Door = FSpaceSeatLevel::Afar();
		UPointLightComponent* Fixed[] = {BerthLight.Get(), TaskLight.Get(), DeskLamp.Get(), BedLamp.Get(), DoorLamp.Get()};
		for (int32 I = 0; I < 5; ++I)
		{
			const float Change = I < 4 ? Room/RoomGiven : Door/DoorGiven;
			if (Fixed[I] && Change != 1.f) { Fixed[I]->SetIntensity(Fixed[I]->Intensity*Change); }
		}
		RoomGiven = Room; DoorGiven = Door;
	}
	if (auto* Lamp = TaskLight.Get()) { Lamp->SetVisibility(bNear && bTask); }
	if (auto* Lamp = BerthLight.Get()) { Lamp->SetVisibility(bNear && bBed); }
	if (auto* Lamp = BedLamp.Get()) { Lamp->SetVisibility(bNear && bBed); }
	if (auto* Lamp = DeskLamp.Get()) { Lamp->SetVisibility(bNear && bBench); }
	if (auto* Lamp = DoorLamp.Get()) { Lamp->SetVisibility(bLoading); }
	if (auto* Lamp = HelmLamp.Get())
	{
		Lamp->SetVisibility(bInstruments);
		Lamp->SetLightColor(!bPowered ? FLinearColor(1.f,.42f,.15f)
			: bRed ? FLinearColor(1.f,.381f,.226f) : wyvern2::Calm() ? FLinearColor(1.f,.93f,.84f) : FLinearColor(.626f,.876f,1.f));
		Lamp->SetIntensity(FSpaceSeatLevel::Share() * (!bPowered ? 780.f : bNormal ? 13750.f : bRed ? 12550.f : 3260.f));
	}
	for (auto& Knee : KneeLamps)
	{
		if (auto* Lamp = Knee.Get())
		{
			Lamp->SetVisibility(bInstruments && bPowered);
			Lamp->SetLightColor(bRed ? FLinearColor(1.f,.36f,.2f) : FLinearColor(1.f,.83f,.62f));
			static const float Gain = [] { float G = 1.f; FParse::Value(FCommandLine::Get(), TEXT("KneeGain="), G); return G; }();
			Lamp->SetIntensity(FSpaceSeatLevel::Share() * Gain * (bNormal ? 2600.f : bRed ? 1900.f : 700.f));
		}
	}
}

void FSpaceWyvernCabin::UpdateDoorway(const FVector& EyeCm)
{
	auto* Opening = Doorway.Get();
	auto* Fill = HoldBounce.Get();
	if (!Opening || !Fill) { return; }
	double Lumens = 0.;
	if (Sun.IsValid() && !Ship->IsHidden() && !Ship->IsRampShut() && FVector::DistSquared(EyeCm,Opening->GetComponentLocation()) < FMath::Square(5200.))
	{
		const APlanetActor* World = Ship->Body();
		const FVector ToSun = -Sun->GetForwardVector();
		const FVector Local = Ship->GetActorQuat().UnrotateVector(ToSun);
		const FVector Up = IsValid(World) ? World->UpAt(Ship->GetActorLocation()) : Ship->GetActorUpVector();
		const double Air = IsValid(World) ? 1.-FMath::SmoothStep(9000.,62000.,Ship->AltitudeM()) : 0.;
		const auto Day = wyvern::canopy::Doorway(ToSun.Dot(Up),{Local.X,Local.Y,Local.Z},Air,Ship->RampState(),!Sun->IsVisible() || Sun->Intensity<1.f);
		Lumens = Day.Lumens;
		if (Lumens > 40. && FMath::Abs(DoorwayWas-Lumens) > .012*Lumens)
		{
			DoorwayWas = Lumens;
			static const auto Gain = [](const TCHAR* Name, float Else) { FParse::Value(FCommandLine::Get(), Name, Else); return Else; };
			static const double DoorGain = Gain(TEXT("HoldGain="), 2.2f), FillGain = Gain(TEXT("HoldFill="), .36f);
			const FLinearColor Tint(static_cast<float>(Day.Tint.x),static_cast<float>(Day.Tint.y),static_cast<float>(Day.Tint.z));
			Opening->SetIntensity(static_cast<float>(DoorGain*Lumens));
			Opening->SetLightColor(Tint);
			Fill->SetIntensity(static_cast<float>(FillGain*Lumens));
			Fill->SetLightColor(FLinearColor(1.f,.94f,.87f)*.5f + Tint*.5f);
			if (FMath::Abs(DoorwaySaid-Lumens) > .25*FMath::Max(Lumens, 1000.))
			{
				DoorwaySaid = Lumens;
				UE_LOG(LogTemp, Display, TEXT("[hold light] %.0f lm of daylight at the ramp, x%.2f, fill %.0f lux"), Lumens, DoorGain, FillGain*Lumens);
			}
		}
	}
	const bool bLit = Lumens > 40.;
	if (Opening->IsVisible() != bLit) { Opening->SetVisibility(bLit); }
	if (Fill->IsVisible() != bLit) { Fill->SetVisibility(bLit); }
}

void FSpaceWyvernCabin::UpdateBelly(const FVector& EyeCm)
{
	auto* Pad = BellyBounce.Get();
	if (!Pad) { return; }
	double Lux = 0.;
	// (There are no shadows to stop it at the deck, so it is out while the eye is inside.)
	if (Sun.IsValid() && Ship->IsLanded() && !Ship->IsHidden() && !Ship->IsInCabin(EyeCm)
		&& FVector::DistSquared(EyeCm,Pad->GetComponentLocation()) < FMath::Square(9000.))
	{
		const APlanetActor* World = Ship->Body();
		const FVector Up = IsValid(World) ? World->UpAt(Ship->GetActorLocation()) : Ship->GetActorUpVector();
		const auto Day = wyvern::canopy::Belly((-Sun->GetForwardVector()).Dot(Up),1.,!Sun->IsVisible() || Sun->Intensity<1.f);
		Lux = Day.Lumens;
		if (Lux > 20. && FMath::Abs(BellyWas-Lux) > .012*Lux)
		{
			BellyWas = Lux;
			static const float Gain = [] { float G = 1.f; FParse::Value(FCommandLine::Get(), TEXT("BellyGain="), G); return G; }();
			Pad->SetIntensity(static_cast<float>(Gain*Lux*BellyWide*BellyLong*1.e-4));
			Pad->SetLightColor(FLinearColor(static_cast<float>(Day.Tint.x),static_cast<float>(Day.Tint.y),static_cast<float>(Day.Tint.z)));
			for (const auto& Each : PodBounce)
			{
				if (auto* Side = Each.Get()) { Side->SetIntensity(static_cast<float>(Gain*Lux*PodWide*PodLong*1.e-4)); Side->SetLightColor(Pad->GetLightColor()); }
			}
		}
	}
	if (Pad->IsVisible() != (Lux > 20.)) { Pad->SetVisibility(Lux > 20.); }
	for (const auto& Each : PodBounce) { if (auto* Side = Each.Get(); Side && Side->IsVisible() != (Lux > 20.)) { Side->SetVisibility(Lux > 20.); } }
}

double FSpaceWyvernCabin::Daylight() const
{
	if (!Sun.IsValid() || !Sun->IsVisible() || Sun->Intensity < 1.f) { return 0.; }
	const APlanetActor* World = Ship->Body();
	const FVector Up = IsValid(World) ? World->UpAt(Ship->GetActorLocation()) : Ship->GetActorUpVector();
	return FMath::SmoothStep(-.02,.3,(-Sun->GetForwardVector()).Dot(Up));
}

void FSpaceWyvernCabin::UpdateRampLamps(const FVector& EyeCm)
{
	// Lit while the ramp is down. By day they are run up, or the sun outside would leave nothing of them.
	double Want = 0., Inside = 0.;
	if (Ship->IsLanded() && !Ship->IsHidden() && !Ship->IsWrecked() && Ship->RampState() > .02)
	{
		const double High = Daylight();
		static const float Gain = [] { float G = 1.f; FParse::Value(FCommandLine::Get(), TEXT("RampGain="), G); return G; }();
		Want = Gain*FSpaceSeatLevel::Afar()*FMath::Lerp(1500.,30000.,High)*FMath::SmoothStep(0.,.5,Ship->RampState());
		static const float Entry = [] { float G = 1.f; FParse::Value(FCommandLine::Get(), TEXT("EntryGain="), G); return G; }();
		Inside = Ship->IsPowerPlantOnline() ? Entry*FSpaceSeatLevel::Share()*FMath::Lerp(7000.,46000.,High)*FMath::SmoothStep(0.,.5,Ship->RampState()) : 0.;
	}
	// It is there for those who look in from the sun. Aboard the eye opens, and full on from behind it takes every shadow out of the hold.
	const FVector Eye = Ship->GetActorTransform().InverseTransformPosition(EyeCm);
	const double Aboard = FMath::Abs(Eye.Y) < 230. && Eye.Z > -60. && Eye.Z < 330. && Eye.X < 900. ? FMath::SmoothStep(-1000.,-760.,Eye.X) : 0.;
	EntryAboard += (Aboard-EntryAboard)*.075;		// (every .08 s: about a second)
	// (With one eye aboard its share of the hold's light goes up like that of the other lamps there.)
	Inside *= FMath::Lerp(1.,FSpaceSeatLevel::OneEye(*Ship) ? .28*FSpaceSeatLevel::ShareInCabin()/FSpaceSeatLevel::Share() : .28,EntryAboard);
	if (auto* Lamp = EntryLamp.Get())
	{
		if (Lamp->IsVisible() != (Inside > 0.)) { Lamp->SetVisibility(Inside > 0.); }
		if (Inside > 0. && FMath::Abs(Lamp->Intensity-Inside) > .01*Inside) { Lamp->SetIntensity(static_cast<float>(Inside)); }
	}
	for (const auto& Lamp : RampLamps)
	{
		auto* Strip = Lamp.Get();
		if (!Strip) { continue; }
		if (Strip->IsVisible() != (Want > 0.)) { Strip->SetVisibility(Want > 0.); }
		if (Want > 0. && FMath::Abs(Strip->Intensity-Want) > .01*Want) { Strip->SetIntensity(static_cast<float>(Want)); }
	}
}

void FSpaceWyvernCabin::UpdateCanopy(const double Dt, const FVector& EyeCm)
{
	auto* Glass = Canopy.Get();
	const APlanetActor* World = Ship->Body();
	if ((!Glass && !Doorway.IsValid()) || (CanopySec -= Dt) > 0.) { return; }
	CanopySec = .08;
	if (!Sun.IsValid())
	{
		for (TActorIterator<ADirectionalLight> It(Ship->GetWorld()); It; ++It)
		{
			auto* Beam = Cast<UDirectionalLightComponent>(It->GetLightComponent());
			if (Beam && Beam->IsUsedAsAtmosphereSunLight()) { Sun = Beam; break; }
		}
	}
	UpdateDoorway(EyeCm);
	UpdateBelly(EyeCm);
	UpdateRampLamps(EyeCm);
	if (!Glass) { return; }
	const bool bShow = Sun.IsValid() && !Ship->IsHidden() && FVector::DistSquared(EyeCm,Glass->GetComponentLocation()) < FMath::Square(2600.);
	double Lumens = 0.;
	if (bShow)
	{
		const FVector ToSun = -Sun->GetForwardVector();
		const FVector Local = Ship->GetActorQuat().UnrotateVector(ToSun);
		const FVector Up = IsValid(World) ? World->UpAt(Ship->GetActorLocation()) : Ship->GetActorUpVector();
		const double Air = IsValid(World) ? 1.-FMath::SmoothStep(9000.,62000.,Ship->AltitudeM()) : 0.;
		const auto Day = wyvern::canopy::Through(ToSun.Dot(Up),{Local.X,Local.Y,Local.Z},Air,!Sun->IsVisible() || Sun->Intensity<1.f);
		Lumens = Day.Lumens;
		if (Lumens > 40. && FMath::Abs(CanopyWas-Lumens) > .012*Lumens)
		{
			CanopyWas = Lumens;
			static const auto Gain = [](const TCHAR* Name, float Else) { FParse::Value(FCommandLine::Get(), Name, Else); return Else; };
			static const double GlassGain = Gain(TEXT("CanopyGain="), 2.4f), FillGain = Gain(TEXT("CanopyFill="), .35f);
			Glass->SetIntensity(static_cast<float>(GlassGain*Lumens));
			if (FMath::Abs(CanopySaid-Lumens) > .25*FMath::Max(Lumens, 1000.))
			{
				CanopySaid = Lumens;
				UE_LOG(LogTemp, Display, TEXT("[canopy] %.0f lm of daylight, glass x%.2f, fill %.0f lux"), Lumens, GlassGain, FillGain*Lumens);
			}
			Glass->SetLightColor(FLinearColor(static_cast<float>(Day.Tint.x),static_cast<float>(Day.Tint.y),static_cast<float>(Day.Tint.z)));
			if (auto* Floor = Bounce.Get())
			{
				Floor->SetIntensity(static_cast<float>(FillGain*Lumens));
				Floor->SetLightColor(FLinearColor(1.f,.93f,.85f)*.5f + FLinearColor(static_cast<float>(Day.Tint.x),static_cast<float>(Day.Tint.y),static_cast<float>(Day.Tint.z))*.5f);
			}
		}
	}
	const bool bLit = Lumens > 40.;
	if (Glass->IsVisible() != bLit) { Glass->SetVisibility(bLit); }
	if (auto* Floor = Bounce.Get(); Floor && Floor->IsVisible() != bLit) { Floor->SetVisibility(bLit); }
}

void FSpaceWyvernCabin::Tick(const double Dt, const FVector& EyeCm)
{
	if (!Ship.IsValid()) { return; }
	const bool bPowered = Ship->IsPowerPlantOnline() && !Ship->IsWrecked();
	const bool bNear = !Ship->HasPilot() && !Ship->IsHidden() && FVector::DistSquared(EyeCm, Ship->GetActorLocation()) < 1200.*1200.;
	// Only one extra local shadow map, and only while actually walking
	// aboard a stationary ship. Camera exits and takeoff both release it.
	static const bool bKeyShadows = !FParse::Param(FCommandLine::Get(),TEXT("NoWyvernKeyShadows"));
	if (bKeyShadows && BerthKey.IsValid())
	{
		const bool bWant = bNear && bPowered && Ship->CabinLightMode()!=0 && Ship->IsLanded() && Ship->IsInCabin(EyeCm);
		if (bKeyOn != bWant)
		{
			bKeyOn = bWant;
			BerthKey->SetCastShadows(bKeyOn);
		}
	}
	if (Courier) { Courier->Tick(bNear,bPowered); }
	KeepBench(Dt);
	if (Desk.Step(Dt, bCrewLowered ? 1.15 : .53)) { MoveDesk(); }
	if (Shade.Step(Dt, 1.32)) { MoveBerth(); }
	MoveDrawer(Dt,bNear);
	SampleIn -= Dt;
	if (bNear && SampleIn <= 0.)
	{
		if (const auto* Mode = Game()) { RefreshFreight(*Mode); }
		SampleIn = .25;
	}
	ProjectSec = FMath::Max(0., ProjectSec-Dt);
	for (int32 i = 0; i < CaseCount; ++i)
	{
		const double Want = i == Selected && ProjectSec > 0. ? 3.7 : 0.;
		double& Travel = Extensions[i];
		if (Travel != Want && Cases[i].IsValid())
		{
			Travel = FMath::FInterpConstantTo(Travel, Want, Dt, 19.);
			Cases[i]->SetRelativeLocation(FVector(ShelfX(i), -90.8 + Travel, ShelfZ(i)));
		}
	}
	UpdateLighting(bPowered, bNear);
	UpdateCanopy(Dt, EyeCm);
	if (const USpaceDiegeticScreenComponent* Station = Bedside())
	{
		WeatherSampleSec -= Dt;
		if (bNear && bPowered && WeatherSampleSec <= 0.
			&& FVector::DistSquared(EyeCm,Station->GetComponentLocation()) < 580.*580.)
		{
			const APlanetActor* Body = Ship->Body();
			Exterior = IsValid(Body) ? Body->WeatherAt(Ship->GetActorLocation()) : planet::Weather{};
			WeatherSampleSec = .4;
		}
	}
	// Never compete with helm screens for render targets in flight.
	for (auto& Link : Readers)
	{
		if (auto* Panel = Link.Get())
		{
			Panel->SetPowered(bPowered);
			if (bNear)
			{
				Panel->TickScreen(Dt, EyeCm);
			}
			else if (Panel->HasLeasedRenderTarget() || Panel->IsFocused())
			{
				Panel->ClearHover();
				Panel->SetFocused(false);
				Panel->TickScreen(Dt, Panel->GetComponentLocation() + FVector(5000.,0.,0.));
			}
		}
	}
}

FSpaceWyvernCabin::FHit FSpaceWyvernCabin::Focus(const ASpaceCharacter& By) const
{
	if (!Ship.IsValid() || !By.IsAboard() || By.IsCarrying() || Ship->HasPilot()) { return {}; }
	const FTransform& Pose = Ship->GetActorTransform();
	return Reach(CabinLocal(Pose.InverseTransformPositionNoScale(By.InteractionHeadCm())),
		CabinLocal(Pose.InverseTransformVectorNoScale(By.InteractionAim())), Desk.Ease(), Shade.Ease());
}

FString FSpaceWyvernCabin::Prompt(const ASpaceCharacter& By) const
{
	if (Courier && Courier->Load() && Courier->Aimed(By)) { return TEXT("Take field kit   /   25 kg"); }
	const FHit Hit = Focus(By);
	switch (Hit.Which)
	{
	case EControl::Ramp:
	{
		const bool bOpen = !Ship->IsRampGoingOpen();
		const FString Why = Ship->RampBlocked(bOpen);
		return Why.IsEmpty() ? FString(bOpen ? TEXT("Lower cargo ramp") : TEXT("Raise cargo ramp")) : Why;
	}
	case EControl::Scan: return TEXT("Scan next cargo case");
	case EControl::Desk: return Desk.Open ? TEXT("Stow workbench") : TEXT("Lower workbench");
	case EControl::Reading: return bReadingLight ? TEXT("Switch off reading lamp") : TEXT("Switch on reading lamp");
	case EControl::Shade: return Shade.Open ? TEXT("Close berth shutter") : TEXT("Open berth shutter");
	case EControl::Tools: return TEXT("Exchange tools and supplies");
	case EControl::Drawer:
		if (ActiveDrawer != INDEX_NONE) { return bAwaitingDrawer ? TEXT("Opening stores") : TEXT("Closing stores"); }
		return Hit.Bay == 0 && Bedside() ? TEXT("Open kit drawer") : TEXT("Open stores");
	case EControl::TrayLatch:
		if (Arrangement[Hit.Bay] == EFreight::Empty) { return TEXT("Stow supplies in the hold"); }
		if (Hit.Bay == Selected && ProjectSec > 0.) { return TEXT("Open pack and hold"); }
		return FString::Printf(TEXT("Inspect case %02d   /   %s"), Hit.Bay+1, CargoTag(Arrangement[Hit.Bay]));
	default: return {};
	}
}

bool FSpaceWyvernCabin::Use(ASpaceCharacter& By)
{
	if (Courier && Courier->Retrieve(By)) { return true; }
	const FHit Hit = Focus(By);
	switch (Hit.Which)
	{
	case EControl::Ramp: Perform(EAction::Ramp); break;
	case EControl::Scan: Perform(EAction::Scan); break;
	case EControl::Desk: Perform(EAction::Desk); break;
	case EControl::Reading: Perform(EAction::Read); break;
	case EControl::Shade: Perform(EAction::Shade); break;
	case EControl::Drawer: Perform(Bedside() ? EAction::Drawer : EAction::Stow,Hit.Bay); break;
	case EControl::Tools: Perform(EAction::Stow); break;
	case EControl::TrayLatch:
		if (Arrangement[Hit.Bay] == EFreight::Empty || (Hit.Bay == Selected && ProjectSec > 0.))
		{
			Perform(EAction::Stow);
		}
		else
		{
			Perform(EAction::SelectCase, Hit.Bay);
		}
		break;
	default: return false;
	}
	return true;
}

void FSpaceWyvernCabin::Select(const int32 Bay)
{
	if (Bay < 0 || Bay >= CaseCount || Arrangement[Bay] == EFreight::Empty) { return; }
	Selected = Bay;
	ProjectSec = 3.;
	SpaceMechAudio::PlayOneShot(Ship->GetWorld(), ESpaceMechSound::ElevatorLatch,
		Ship->GetActorTransform().TransformPositionNoScale(FVector(ShelfX(Bay), -69.7, ShelfZ(Bay))), .31f, 1.47f);
}

void FSpaceWyvernCabin::Perform(const EAction Action, const int32 Index)
{
	ASpaceGameMode* Mode = Game();
	const ASpaceCharacter* Walker = Mode ? Mode->PlayerCharacter() : nullptr;
	if (!IsValid(Walker) || !Walker->IsAboard() || Walker->IsCarrying() || Ship->HasPilot()) { return; }
	const auto Click = [&](const FVector& AtM, const ESpaceMechSound Cue, const float Pitch)
	{
		SpaceMechAudio::PlayOneShot(Ship->GetWorld(), Cue, Ship->FromShipM(AtM), .38f, Pitch);
	};
	switch (Action)
	{
	case EAction::Drawer:
	{
		if (ActiveDrawer != INDEX_NONE || Index < 0 || Index >= DrawerCount || !Drawers[Index].IsValid()
			|| !DrawerBlock.IsValid() || ASpaceGameMode::IsMenuOpen(Mode)) { break; }
		const auto Clear = [this, Index](const FVector& World, double Radius)
		{
			return DrawerIsClear(Index,CabinLocal(Ship->ToShipM(World)*100.),Radius);
		};
		const FVector Home = InCabin(DrawerCentre(Index,0.));
		if (!Clear(Walker->GetActorLocation(),Walker->GetCapsuleComponent()->GetScaledCapsuleRadius()))
		{
			Mode->Announce(TEXT("Step back to open the drawer"));
			Click(Home*.01,ESpaceMechSound::DoorDenied,1.58f);
			break;
		}
		for (TActorIterator<ASpaceNpc> It(Ship->GetWorld()); It; ++It)
		{
			if (It->IsUpright() && It->ShipAboard() == Ship.Get() && !Clear(It->Feet(),33.))
			{
				Mode->Announce(TEXT("Someone is standing in front of the drawer"));
				Click(Home*.01,ESpaceMechSound::DoorDenied,1.58f);
				return;
			}
		}
		ActiveDrawer = Index;
		bAwaitingDrawer = true;
		LockerTravel.Open = true;
		// Reserve the swept footprint for the entire stroke. This avoids
		// pushing a capsule which walks over the opening after the click.
		DrawerBlock->SetRelativeLocation(Home-FVector(0.,12.2,0.));
		DrawerBlock->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Click(Home*.01,ESpaceMechSound::DoorSlideOpen,1.84f);
		break;
	}
	case EAction::Fitter:
		Click(FVector(.572,1.134,1.432), ESpaceMechSound::ElevatorLatch, 1.72f);
		FSpaceWyvernFitter::Call(*Ship.Get(),*Mode);
		break;
	case EAction::Stow:
		Mode->OpenShipStore();
		SampleIn = 0.;
		break;
	case EAction::Ramp:
		if (!Ship->SetRamp(!Ship->IsRampGoingOpen()))
		{
			Mode->Announce(Ship->RampBlocked(!Ship->IsRampGoingOpen()));
		}
		break;
	case EAction::Read:
		bReadingLight = !bReadingLight;
		Click(FVector(3.508,.928,1.48), ESpaceMechSound::ElevatorLatch, 1.64f);
		break;
	case EAction::WorkLight:
		bWorkLight = !bWorkLight;
		Click(FVector(-4.04,-.925,1.631), ESpaceMechSound::ElevatorLatch, 1.43f);
		break;
	case EAction::Shade:
		Shade.Open = !Shade.Open;
		Click(FVector(2.55,1.113,1.42), Shade.Open ? ESpaceMechSound::DoorSlideOpen : ESpaceMechSound::DoorSlideClose, 1.19f);
		break;
	case EAction::Desk:
		if (!Desk.Open && !DeskIsClear(CabinLocal(Ship->ToShipM(Walker->GetActorLocation())*100.),
			Walker->GetCapsuleComponent()->GetScaledCapsuleRadius()))
		{
			Mode->Announce(TEXT("Step back to lower the workbench"));
			Click(FVector(.57,1.,.72), ESpaceMechSound::DoorDenied, 1.31f);
			break;
		}
		if (!Desk.Open)
		{
			for (TActorIterator<ASpaceNpc> It(Ship->GetWorld()); It; ++It)
			{
				if (It->IsUpright() && It->ShipAboard() == Ship.Get()
					&& !DeskIsClear(CabinLocal(Ship->ToShipM(It->Feet())*100.), 33.))
				{
					Mode->Announce(TEXT("Someone is standing at the workbench"));
					Click(FVector(.57,1.,.72), ESpaceMechSound::DoorDenied, 1.31f);
					return;
				}
			}
		}
		Desk.Open = !Desk.Open;
		MoveDesk();
		Click(FVector(.57,1.,.72), ESpaceMechSound::ShipHydraulicActuate, Desk.Open ? 1.42f : 1.67f);
		break;
	case EAction::CycleLamp:
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin, (Ship->CabinLightMode()+1)%3);
		break;
	case EAction::Diagnostics: bDiagnostic = !bDiagnostic; break;
	case EAction::BayPrev: ServiceBay = FMath::Max(ServiceBay-3, 0); break;
	case EAction::BayNext: ServiceBay = FMath::Min(ServiceBay+3, Ship->Machinery().Bays().Num()-1); break;
	case EAction::SelectBay: ServiceBay = Index; break;
	case EAction::Scan:
	case EAction::SelectCase:
	{
		int32 Bay = Index;
		if (Action == EAction::Scan)
		{
			Bay = Selected;
			for (int32 i = 0; i < CaseCount; ++i)
			{
				Bay = (Bay+1) % CaseCount;
				if (Arrangement[Bay] != EFreight::Empty) { break; }
			}
		}
		if (Bay < 0 || Bay >= CaseCount) { break; }
		const EFreight Family = Arrangement[Bay];
		if (Family == EFreight::Empty)
		{
			Mode->Announce(TEXT("No cargo loaded"));
			break;
		}
		int32 Ordinal = 0;
		for (int32 i = 0; i < Bay; ++i) { Ordinal += Arrangement[i] == Family ? 1 : 0; }
		TArray<int32, TInlineAllocator<8>> Matching;
		for (int32 i = 0; i < Manifest.Num(); ++i)
		{
			if (Manifest[i].Family == Family) { Matching.Add(i); }
		}
		if (Matching.IsEmpty()) { break; }
		CargoLine = Matching[Ordinal % Matching.Num()];
		Select(Bay);
		Mode->Announce(FString::Printf(TEXT("CASE %02d   /   %s   /   %s"), Bay+1, *Manifest[CargoLine].Name,
			*Manifest[CargoLine].Detail));
		break;
	}
	case EAction::FreightPrev:
	case EAction::FreightNext:
	case EAction::SelectLine:
	{
		if (Manifest.IsEmpty()) { break; }
		CargoLine = FMath::Clamp(Action == EAction::SelectLine ? Index :
			CargoLine + (Action == EAction::FreightNext ? 3 : -3), 0, Manifest.Num()-1);
		for (int32 i = 0; i < CaseCount; ++i)
		{
			if (Arrangement[i] == Manifest[CargoLine].Family) { Select(i); break; }
		}
		break;
	}
	}
}

namespace
{
	struct FCabinInk
	{
		// The hold eye adaptation is several stops brighter than the
		// forward canopy. Keep selected rows dark enough for light text.
		const FLinearColor Back{.0009f, .0021f, .0036f};
		const FLinearColor Pad{.0024f, .0072f, .0108f};
		const FLinearColor Line{.011f, .041f, .059f};
		const FLinearColor Bright{.663f, .867f, .914f};
		const FLinearColor Muted{.247f, .501f, .577f};
		const FLinearColor Ice{.12f, .781f, 1.f};
		const FLinearColor Leaf{.294f, .963f, .669f};
		const FLinearColor Bronze{1.f, .51f, .206f};
		const FLinearColor Alert{1.f, .186f, .077f};
		FLinearColor Tag(const Freight Which) const
		{
			return Which == Freight::Cold ? Ice : Which == Freight::Supply ? Leaf : Which == Freight::Dry ? Bronze : Line;
		}
	};

	void CabinLabel(const FSpacePaint& Pen, const FString& Value, float X, float Y, float Width, float Size,
		const FLinearColor& Ink, FSpacePaint::EStyle Style = FSpacePaint::Bold)
	{
		const float Needed = Pen.Measure(Value, Size, Style);
		const float Fit = Needed > Width ? Size * Width / Needed : Size;
		if (Fit < Size*.7f)
		{
			int32 End = FMath::Max(1, FMath::FloorToInt32((Value.Len() * Fit / Size) / .7f) - 2);
			FString Label = Value.Left(End) + TEXT("...");
			while (End > 1 && Pen.Measure(Label, Size*.7f, Style) > Width) { Label = Value.Left(--End) + TEXT("..."); }
			Pen.Text(Label, X, Y+Size*.15f, Size*.7f, Ink, FSpacePaint::Left, Style);
		}
		else
		{
			Pen.Text(Value, X, Y+(Size-Fit)*.5f, Fit, Ink, FSpacePaint::Left, Style);
		}
	}

	void CabinPlan(const FSpacePaint& Pen, const FCabinInk& Ink, const FSpaceBay& Bay)
	{
		const auto Point = [](const double X, const double Y) { return FVector2D(819.+Y*9.4, 287.-X*9.4); };
		for (int32 i = -3; i <= 3; ++i)
		{
			Pen.Line(641.f, 270.f+32.f*i, 995.f, 270.f+32.f*i, Ink.Pad);
			Pen.Line(819.f+42.f*i, 159.f, 819.f+42.f*i, 387.f, Ink.Pad);
		}
		// Top view in metres. The locator uses the selected ship bay's actual mount.
		for (double Sign : {-1., 1.})
		{
			const FVector2D Outline[] = {{13.7,0.}, {13.2,.84}, {8.3,1.91}, {5.41,2.61}, {5.46,3.3},
				{4.91,4.85}, {3.42,5.36}, {-3.25,10.46}, {-7.64,10.9}, {-5.69,5.11}, {-6.51,5.17},
				{-9.08,6.79}, {-10.68,6.79}, {-8.43,5.17}, {-10.91,4.89}, {-10.91,3.31},
				{-7.67,3.03}, {-7.55,1.27}, {-7.55,0.}};
			FVector2D Prev = Point(13.7,0.);
			for (const FVector2D& P : Outline)
			{
				const FVector2D Next = Point(P.X, P.Y*Sign);
				if (Prev != Next)
				{
					Pen.Triangle(Point(-3.,0.), Prev, Next, Ink.Pad);
					Pen.Line(Prev, Next, Ink.Muted, 2.f);
				}
				Prev = Next;
			}
			Pen.Line(Point(-6.7, Sign*2.2), Point(4.2, Sign*1.79), Ink.Line, 2.f);
			Pen.Line(Point(-5.2, Sign*9.7), Point(-5.2, Sign*4.5), Ink.Line, 2.f);
			Pen.Line(Point(-9.2, Sign*4.2), Point(-4.7, Sign*4.1), Ink.Muted, 5.f);
			Pen.Line(Point(9.3, Sign*1.1), Point(6.2, Sign*1.4), Ink.Ice, 3.f);
		}
		const FVector2D P = Point(Bay.AtM.X, Bay.AtM.Y);
		const float X = static_cast<float>(P.X);
		const float Y = static_cast<float>(P.Y);
		Pen.Disc(X, Y, 7.f, Ink.Bronze);
		Pen.Arc(X, Y, 15.f, Ink.Bronze, 3.f);
		Pen.Line(X+19.f, Y, 988.f, Y, Ink.Bronze, 2.f);
	}

	void CabinGauge(const FSpacePaint& Pen, const FCabinInk& Ink, const float Y, const TCHAR* Title,
		const double Fraction, const FLinearColor& Colour)
	{
		Pen.Text(Title, 649.f, Y, 25.f, Ink.Muted, FSpacePaint::Left, FSpacePaint::Bold, 28);
		Pen.Text(FString::Printf(TEXT("%.0f%%"), Fraction*100.), 983.f, Y-2.f, 27.f, Ink.Bright, FSpacePaint::Right, FSpacePaint::Mono);
		Pen.Bar(649.f, Y+39.f, 334.f, 8.f, Fraction, Colour);
	}
}

void FSpaceWyvernCabin::DrawBedside(const FSpacePaint* Paint, const FString& Hover, TArray<FSpaceScreenButton>& Buttons)
{
	if (!Ship.IsValid()) { return; }
	const FCabinInk Ink;
	const FSpacePaint* Pen = Paint && Paint->Canvas ? Paint : nullptr;
	if (Pen)
	{
		const FVector Local = Ship->GetActorQuat().UnrotateVector(PlanetUnreal::Direction(Exterior.windMps));
		const double Wind = Local.Size2D();
		const bool bAir = Exterior.column > .001;
		const bool bWet = Exterior.shower > .045 && bAir;
		const bool bSnow = Exterior.snowFraction > .5;
		const TCHAR* Sky = !bAir ? TEXT("VACUUM") : bWet ? (bSnow ? TEXT("SNOW") : TEXT("RAIN"))
			: Exterior.cloud > .72 ? TEXT("OVERCAST") : Exterior.cloud > .28 ? TEXT("BROKEN") : TEXT("CLEAR");
		const FLinearColor Lit = bWet ? Ink.Ice : Ink.Bronze;
		Pen->Rect(0.f,0.f,512.f,512.f,Ink.Back);
		Pen->Text(TEXT("BERTH  01"),25.f,18.f,37.f,Ink.Bright,FSpacePaint::Left,FSpacePaint::Bold,46);
		Pen->Text(Ship->IsRampShut() ? TEXT("SEALED") : TEXT("OPEN"),489.f,24.f,28.f,
			Ship->IsRampShut() ? Ink.Leaf : Ink.Bronze,FSpacePaint::Right,FSpacePaint::Mono);
		Pen->Rect(23.f,72.f,466.f,5.f,Ink.Line);
		Pen->Text(TEXT("EXTERIOR"),24.f,96.f,23.f,Ink.Muted,FSpacePaint::Left,FSpacePaint::Bold,75);
		Pen->Text(Sky,22.f,130.f,39.f,Lit,FSpacePaint::Left,FSpacePaint::Bold);
		Pen->Text(bAir ? FString::Printf(TEXT("%.1f m/s"),Wind) : FString(TEXT("--")),
			24.f,185.f,36.f,Ink.Bright,FSpacePaint::Left,FSpacePaint::Mono);
		// Flow is relative to the cabin floor. The split nose at twelve
		// o'clock prevents confusing this with an absolute-heading dial.
		const FVector2D C(377.,198.);
		Pen->Arc(377.f,198.f,92.f,Ink.Line,3.f);
		for (int32 i=0; i<24; ++i)
		{
			const double A = i*UE_DOUBLE_PI/12.;
			const FVector2D D(FMath::Sin(A),-FMath::Cos(A));
			Pen->Line(C+D*(i%3 ? 81. : 72.),C+D*90.,i%3 ? Ink.Line : Ink.Muted,3.f);
		}
		Pen->Triangle(C+FVector2D(-12.,-76.),C+FVector2D(0.,-99.),C+FVector2D(12.,-76.),Ink.Bright);
		if (bAir && Wind>.05)
		{
			const FVector2D D(Local.Y/Wind,-Local.X/Wind);
			const FVector2D Side(-D.Y,D.X);
			Pen->Line(C-D*56.,C+D*18.,Ink.Ice,8.f);
			Pen->Triangle(C+D*61.,C+D*15.+Side*19.,C+D*15.-Side*19.,Ink.Ice);
		}
		else
		{
			Pen->Disc(377.f,198.f,7.f,Ink.Muted);
		}
		Pen->Text(TEXT("WIND"),25.f,242.f,22.f,Ink.Muted,FSpacePaint::Left,FSpacePaint::Bold,82);
		Pen->Text(TEXT("CLOUD"),25.f,315.f,24.f,Ink.Muted,FSpacePaint::Left,FSpacePaint::Bold,36);
		Pen->Bar(149.f,325.f,244.f,9.f,bAir ? Exterior.cloud : 0.,Lit);
		Pen->Text(bAir ? FString::Printf(TEXT("%.0f%%"),100.*Exterior.cloud) : FString(TEXT("--")),
			487.f,312.f,27.f,Ink.Bright,FSpacePaint::Right,FSpacePaint::Mono);
	}
	const TWeakPtr<FSpaceWyvernCabin> Weak = AsShared();
	const auto Key = [&](const TCHAR* Name, float X, EAction Action, bool bActive)
	{
		auto& Button = Buttons.AddDefaulted_GetRef();
		Button.Id = Name;
		Button.Label = Name;
		Button.RectPx = FBox2D(FVector2D(X,377.),FVector2D(X+223.,490.));
		Button.RectUV = FBox2D(Button.RectPx.Min/512.,Button.RectPx.Max/512.);
		Button.bActive = bActive;
		Button.bEnabled = true;
		Button.OnClick = [Weak,Action]()
		{
			if (auto Cabin = Weak.Pin()) { Cabin->Perform(Action); }
		};
		if (!Pen) { return; }
		const bool bHot = Button.Id == Hover;
		const FLinearColor C = bHot ? Ink.Bright : bActive ? Ink.Leaf : Ink.Ice;
		Pen->Rect(X,377.f,223.f,113.f,bHot ? Ink.Line : Ink.Pad);
		Pen->Frame(X,377.f,223.f,113.f,C,bHot ? 5.f : 2.f);
		Pen->Text(Name,X+111.5f,415.f,29.f,C,FSpacePaint::Centre,FSpacePaint::Bold);
	};
	Key(TEXT("READING"),23.f,EAction::Read,bReadingLight);
	Key(TEXT("PRIVACY"),266.f,EAction::Shade,!Shade.Open);
}


void FSpaceWyvernCabin::Draw(const bool bEngineering, const FSpacePaint* Paint,
	const FString& Hover, TArray<FSpaceScreenButton>& Buttons)
{
	if (!Ship.IsValid()) { return; }
	const FCabinInk Ink;
	const FSpacePaint* Pen = Paint && Paint->Canvas ? Paint : nullptr;
	const TWeakPtr<FSpaceWyvernCabin> Weak = AsShared();
	const auto Add = [&](const FString& Id, const EAction Action, const float X, const float Y,
		const float W, const float H, bool bActive = false, int32 Index = 0, bool bLabel = true, bool bEnabled = true)
	{
		auto& Button = Buttons.AddDefaulted_GetRef();
		Button.Id = Id;
		Button.Label = Id;
		Button.RectPx = FBox2D(FVector2D(X,Y), FVector2D(X+W,Y+H));
		Button.RectUV = FBox2D(FVector2D(X/1024., Y/640.), FVector2D((X+W)/1024., (Y+H)/640.));
		Button.bActive = bActive;
		Button.bEnabled = bEnabled;
		Button.OnClick = [Weak, Action, Index]()
		{
			if (const auto Active = Weak.Pin()) { Active->Perform(Action, Index); }
		};
		if (!Pen) { return; }
		const bool bHot = bEnabled && Id == Hover;
		const FLinearColor C = !bEnabled ? Ink.Line : bHot ? Ink.Bright : bActive ? Ink.Leaf : Ink.Ice;
		Pen->Rect(X, Y, W, H, bHot ? FLinearColor(.003f,.017f,.026f) : bActive ? FLinearColor(.003f,.014f,.014f) : Ink.Pad);
		if (bHot || bActive)
		{
			Pen->Frame(X, Y, W, H, C, bHot ? 4.f : 2.f);
			Pen->Rect(X,Y,bActive ? 9.f : 5.f,H,bActive ? Ink.Bronze : C);
		}
		if (bLabel)
		{
			const float Size = H > 64.f ? 29.f : 24.f;
			Pen->Text(Id, X+W*.5f, Y+(H-Size)*.46f, Size, C, FSpacePaint::Centre, FSpacePaint::Bold, 22);
		}
	};

	const auto& Bays = Ship->Machinery().Bays();
	const int32 Rows = bEngineering ? Bays.Num() : Manifest.Num();
	const int32 PageCount = FMath::Max(1, (Rows+2)/3);
	const int32 Current = FMath::Clamp(bEngineering ? ServiceBay : CargoLine, 0, FMath::Max(0, Rows-1));
	const int32 PageIndex = Current/3;
	if (Pen)
	{
		Pen->Rect(0.f,0.f,1024.f,640.f,Ink.Back);
		Pen->Rect(24.f, 26.f, 8.f, 42.f, Ink.Ice);
		Pen->Text(bEngineering ? TEXT("ENGINEERING") : TEXT("FREIGHT"), 49.f, 21.f, 42.f, Ink.Bright, FSpacePaint::Left, FSpacePaint::Bold, 84);
		const double Progress = bEngineering ? Ship->HullLevel() : CapacityKg > 0. ? Cargo.Total()/CapacityKg : 0.;
		const FString Total = bEngineering ? FString::Printf(TEXT("HULL  %.0f%%"), Progress*100.) :
			FString::Printf(TEXT("%s  /  %s"), *SpaceItems::MassText(Cargo.Total()), *SpaceItems::MassText(CapacityKg));
		Pen->Text(Total, 1000.f, 25.f, 35.f, Ink.Ice, FSpacePaint::Right, FSpacePaint::Mono);
		Pen->Rect(24.f, 86.f, 976.f, 9.f, Ink.Line);
		Pen->Rect(24.f, 86.f, 976.f * static_cast<float>(FMath::Clamp(Progress,0.,1.)), 9.f,
			bEngineering ? (Progress < .33 ? Ink.Alert : Ink.Leaf) : Ink.Bronze);
		Pen->Text(bEngineering ? TEXT("SYSTEMS") : TEXT("MANIFEST"), 28.f,109.f,24.f,Ink.Muted,FSpacePaint::Left,FSpacePaint::Bold,52);
		Pen->Text(bEngineering ? TEXT("CONDITION") : TEXT("MASS"), 604.f,109.f,24.f,Ink.Muted,FSpacePaint::Right,FSpacePaint::Bold,52);
		Pen->Text(bEngineering ? (bDiagnostic ? TEXT("DIAGNOSTICS") : TEXT("BAY LOCATION")) : TEXT("TRANSFER CASES"),
			637.f,109.f,24.f,Ink.Muted,FSpacePaint::Left,FSpacePaint::Bold,52);
	}
	for (int32 Row = 0; Row < 3; ++Row)
	{
		const int32 Index = PageIndex*3 + Row;
		const float Y = 151.f+81.f*Row;
		if (Index >= Rows)
		{
			if (Pen && Rows > 0) { Pen->Rect(24.f,Y+70.f,586.f,2.f,Ink.Pad); }
			continue;
		}
		Add(FString::Printf(TEXT("%s %02d"), bEngineering ? TEXT("BAY") : TEXT("LOAD"), Index+1),
			bEngineering ? EAction::SelectBay : EAction::SelectLine, 24.f, Y, 586.f, 73.f, Index==Current, Index, false);
		if (!Pen) { continue; }
		const auto* Bay = bEngineering ? &Bays[Index] : nullptr;
		const auto* Line = !bEngineering ? &Manifest[Index] : nullptr;
		const FLinearColor Colour = Bay ? (Bay->IsFailed() ? Ink.Alert : !Bay->bOn || !Bay->IsFitted() ? Ink.Muted : Ink.Leaf)
			: Ink.Tag(Line->Family);
		Pen->Text(FString::Printf(TEXT("%02d"), Index+1), 45.f, Y+20.f, 28.f, Colour, FSpacePaint::Left, FSpacePaint::Mono);
		CabinLabel(*Pen, Bay ? Bay->Name.ToUpper() : Line->Name, 100.f, Y+17.f, 338.f, 32.f, Ink.Bright);
		const FString Metric = Bay ? (!Bay->IsFitted() ? FString(TEXT("EMPTY")) : FString::Printf(TEXT("%.0f%%"), Bay->Health*100.f))
			: SpaceItems::MassText(Line->Mass);
		Pen->Text(Metric, 591.f, Y+19.f, 29.f, Colour, FSpacePaint::Right, FSpacePaint::Mono);
		if (Line && Line->bSealed) { Pen->Rect(100.f,Y+59.f,45.f,4.f,Ink.Bronze); }
	}
	Add(TEXT("PREV"), bEngineering ? EAction::BayPrev : EAction::FreightPrev, 24.f, 396.f, 148.f, 52.f, false, 0, true, PageIndex>0);
	Add(TEXT("NEXT"), bEngineering ? EAction::BayNext : EAction::FreightNext, 462.f, 396.f, 148.f, 52.f, false, 0, true, PageIndex+1 < PageCount);
	if (Pen)
	{
		Pen->Text(FString::Printf(TEXT("%02d / %02d"), PageIndex+1, PageCount), 317.f, 406.f, 28.f,
			Ink.Muted, FSpacePaint::Centre, FSpacePaint::Mono);
		Pen->Rect(24.f, 466.f, 976.f, 2.f, Ink.Line);
		if (!Rows)
		{
			Pen->Text(bEngineering ? TEXT("NO FITTED BAYS") : TEXT("HOLD EMPTY"), 317.f, 226.f, 38.f,
				Ink.Bright, FSpacePaint::Centre, FSpacePaint::Bold, 33);
			if (!bEngineering)
			{
				Pen->Text(TEXT("Stow supplies from your pack"), 317.f, 279.f, 29.f, Ink.Muted, FSpacePaint::Centre);
			}
		}
	}
	if (!bEngineering)
	{
		for (int32 i = 0; i < CaseCount; ++i)
		{
			const EFreight Family = Arrangement[i];
			const float X = 636.f+124.f*(i%3);
			const float Y = i < 3 ? 260.f : 151.f;
			const bool bEmpty = Family == EFreight::Empty;
			Add(FString::Printf(TEXT("%s %02d"), bEmpty ? TEXT("STOW") : TEXT("CASE"), i+1),
				bEmpty ? EAction::Stow : EAction::SelectCase, X, Y, 116.f, 101.f, i==Selected, i, false);
			if (!Pen) { continue; }
			const FLinearColor Colour = Ink.Tag(Family);
			Pen->Text(FString::Printf(TEXT("%02d"), i+1), X+58.f, Y+10.f, 30.f, bEmpty ? Ink.Muted : Ink.Bright,
				FSpacePaint::Centre, FSpacePaint::Mono);
			Pen->Frame(X+24.f, Y+56.f, 68.f, 28.f, Colour, 3.f);
			if (!bEmpty)
			{
				for (float Side : {-1.f, 1.f})
				{
					Pen->Rect(X+55.f+Side*18.f, Y+55.f, 6.f, 30.f, Colour);
				}
				Pen->Rect(X+50.f, Y+55.f, 16.f, 7.f, Colour);
			}
		}
		if (Pen)
		{
			Pen->Text(FString::Printf(TEXT("%d / %d  OCCUPIED"), CasesLoaded(), CaseCount),
				818.f,393.f,26.f,Ink.Muted,FSpacePaint::Centre,FSpacePaint::Mono);
			CabinLabel(*Pen, Rows ? Manifest[Current].Detail : FString(TEXT("Ready to receive freight")).ToUpper(),
				30.f,481.f,960.f,29.f,Rows && Manifest[Current].bSealed ? Ink.Bronze : Ink.Ice);
		}
		Add(TEXT("PACK / HOLD"), EAction::Stow, 24.f, 539.f, 312.f, 76.f, true);
		Add(Ship->IsRampGoingOpen() ? TEXT("RAISE RAMP") : TEXT("LOWER RAMP"), EAction::Ramp, 347.f,539.f,327.f,76.f);
		Add(TEXT("WORK LIGHT"), EAction::WorkLight, 685.f,539.f,315.f,76.f, bWorkLight);
	}
	else
	{
		if (Pen && Bays.IsValidIndex(Current))
		{
			const FSpaceBay& Bay = Bays[Current];
			if (bDiagnostic)
			{
				CabinGauge(*Pen,Ink,165.f,TEXT("HEAT"),Bay.Heat, Bay.Heat > .8f ? Ink.Alert : Ink.Bronze);
				CabinGauge(*Pen,Ink,240.f,TEXT("WEAR"),Bay.Wear, Ink.Bronze);
				CabinGauge(*Pen,Ink,315.f,TEXT("POWER"),Bay.Fed, Ink.Ice);
			}
			else { CabinPlan(*Pen,Ink,Bay); }
			const TCHAR* State = !Bay.IsFitted() ? TEXT("EMPTY") : Bay.IsFailed() ? TEXT("FAILED") :
				!Bay.bOn ? TEXT("OFFLINE") : Bay.Fed < .9f ? TEXT("LOW POWER") : TEXT("ONLINE");
			const FString Status = FString::Printf(TEXT("%s   /   %s"), *Bay.Name.ToUpper(), State);
			CabinLabel(*Pen,Status,30.f,481.f,960.f,29.f,Bay.IsFailed() ? Ink.Alert : Ink.Ice);
		}
		Add(bDiagnostic ? TEXT("SHOW LOCATION") : TEXT("DIAGNOSTICS"), EAction::Diagnostics,636.f,396.f,364.f,52.f,bDiagnostic);
		const bool bOffer = Ship->HasServiceHatch() && Ship->IsLanded() && !ASpaceNpc::AreNpcsDisabled();
		const float Spacing = bOffer ? 246.f : 329.f;
		Add(Desk.Open ? TEXT("STOW DESK") : TEXT("WORKBENCH"), EAction::Desk, 24.f,539.f,Spacing-10.f,76.f,Desk.Open);
		Add(TEXT("CABIN LIGHTS"), EAction::CycleLamp,24.f+Spacing,539.f,Spacing-10.f,76.f,Ship->CabinLightMode()>0);
		Add(Shade.Open ? TEXT("CLOSE BERTH") : TEXT("OPEN BERTH"), EAction::Shade,24.f+2.f*Spacing,539.f,Spacing-10.f,76.f);
		if (bOffer)
		{
			Add(FSpaceWyvernFitter::Key(*Ship.Get()), EAction::Fitter,762.f,539.f,238.f,76.f, FSpaceWyvernFitter::Active(*Ship.Get())!=nullptr);
		}
	}
}
