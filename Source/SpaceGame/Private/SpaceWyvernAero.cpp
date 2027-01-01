#include "SpaceWyvernAero.h"

#include "SpaceWyvernConsole.h"
#include "SpaceWyvernSecond.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "SpaceShip.h"
#include "SpaceWyvernAttitude.h"
#include "SpaceWyvernGlass.h"

namespace
{
	TAutoConsoleVariable<float> WyvernPressureGain(TEXT("space.WyvernVeil"),1.f,
		TEXT("Condensation over the intake and wing, 0 off, 1 normal, 2 double density."));
	TAutoConsoleVariable<float> WyvernDuctGain(TEXT("space.WyvernDuctLight"),1.f,
		TEXT("Baffled light under each pressure lip. 0 off, 1 normal, 2 double flux."));

	FVector VanePivotCm(int32 Side, int32 Lower)
	{
		using namespace spaceflight::vane;
		return FVector(PivotXM,Side ? PivotYM : -PivotYM,PivotZM + (Lower ? -BearingM : BearingM))*100.;
	}

	FVector CursorCm(int32 Side, double PositionM)
	{
		using namespace spaceflight::vane;
		return FVector(PointerXM,Side ? PositionM : -PositionM,PointerZM)*100.;
	}

	FVector GatePivot(int32 Bottom)
	{
		using namespace spaceflight::induction;
		return FVector(GateXM,0.,GateZM+(Bottom ? -BearingM : BearingM))*100.;
	}

	FVector ImpellerAxis(int32 Index)
	{
		using namespace spaceflight::induction;
		const double Side = Index<2 ? -1. : 1.;
		return FVector(RotorXM,Side*(RotorYM+(Index%2 ? RotorOffsetM : -RotorOffsetM)),GateZM)*100.;
	}

	FQuat ImpellerTurn(int32 Index,double Angle)
	{
		// The four bronze tips carry different installation marks.
		static constexpr double Clock[] = {-.73,.29,1.66,2.98};
		return FQuat(FVector::ForwardVector,Angle+Clock[Index]);
	}

	FVector RadiatorPivot(int32 Side)
	{
		using namespace spaceflight::induction;
		return FVector(AxleXM,Side ? AxleYM : -AxleYM,AxleZM)*100.;
	}
}

TSharedPtr<FSpaceWyvernAero> FSpaceWyvernAero::Build(UStaticMeshComponent& Hull, USceneComponent& Console, TFunctionRef<UStaticMesh*(const TCHAR*)> Load,
	bool bWithInstruments)
{
	static const bool bSimple = FParse::Param(FCommandLine::Get(),TEXT("NoWyvernAero"));
	if (bSimple || !Hull.GetOwner()) { return {}; }
	auto* Skin = Load(TEXT("aero"));
	auto* Petal = Load(TEXT("petal"));
	auto* Trim = bWithInstruments ? Load(TEXT("bridge")) : nullptr;
	auto* Needle = bWithInstruments ? Load(TEXT("cursor")) : nullptr;
	if (!Skin || !Petal || (bWithInstruments && (!Trim || !Needle))) { return {}; }

	const auto Rig = MakeShared<FSpaceWyvernAero>();
	Rig->bMeasure = FParse::Param(FCommandLine::Get(),TEXT("CheckAero")) ||
		FParse::Param(FCommandLine::Get(),TEXT("CheckDrive"));
	const auto Mount = [&Hull,&Console](UStaticMesh* Mesh, bool bOutside, bool bPanel=false)
	{
		auto* Part = NewObject<UStaticMeshComponent>(Hull.GetOwner());
		Part->SetupAttachment(bPanel ? &Console : static_cast<USceneComponent*>(&Hull));
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Mesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
		Part->SetGenerateOverlapEvents(false);
		// Retain the main silhouette and self-shadowing. Interior needles
		// should never invalidate the cabin's virtual shadow map.
		Part->SetCastShadow(bOutside);
		Part->bAffectDynamicIndirectLighting = bOutside;
		Part->bAffectDistanceFieldLighting = false;
		return Part;
	};
	Rig->Shell = Mount(Skin,true);
	// The two banks of gates share one full-span transverse axle. Each
	// radiator has its own bearing behind the nearest spoiler. Only install
	// the set if all three meshes have made it into the cook.
	if (!FParse::Param(FCommandLine::Get(),TEXT("NoWyvernInduction")))
	{
		auto* Duct = Load(TEXT("induction"));
		auto* Shutter = Load(TEXT("shutter"));
		auto* Wing = Load(TEXT("radiator"));
		if (Duct && Shutter && Wing)
		{
			Rig->Skinning = Mount(Duct,true);
			if (auto* RotorMesh = Load(TEXT("impeller")))
			{
				for (int32 I=0; I<4; ++I)
				{
					auto* Wheel = Mount(RotorMesh,false);
					Wheel->SetRelativeLocationAndRotation(ImpellerAxis(I),ImpellerTurn(I,0.));
					Wheel->SetCullDistance(5400.f);
					Rig->Impellers[I] = Wheel;
				}
			}
			for (int32 I=0; I<2; ++I)
			{
				Rig->Panels[I] = Mount(Wing,true);
				Rig->Panels[I]->bAffectDynamicIndirectLighting = false;
				Rig->Panels[I]->SetRelativeLocation(RadiatorPivot(I));
				Rig->Gates[I] = Mount(Shutter,true);
				Rig->Gates[I]->bAffectDynamicIndirectLighting = false;
				Rig->Gates[I]->SetRelativeLocation(GatePivot(I));
			}
			Rig->MoveCooling({});
		}
	}
	if (Trim) { Rig->Bridge = Mount(Trim,false,true); }
	for (int32 I=0; I<2; ++I)
	{
		if (Needle)
		{
			Rig->Pointers[I] = Mount(Needle,false,true);
			// Sill strips wash the return side of both pockets and edge of
			// the pressure jamb. The central instrument lamps stop at y=.95.
			Rig->Pocket[I].Build(Hull,wyvern::console::Placement(wyvern2::Chosen()).TransformPosition(FVector(746.,I ? 83. : -83.,112.)),8.2f,71.f,19.f);
		}
		const auto Axis = (VanePivotCm(I,0)+VanePivotCm(I,1))*.5;
		Rig->Spill[I].Build(Hull,Axis-FVector(110.,0.,0.),27.f,138.f);
		for (int32 K=0; K<2; ++K)
		{
			Rig->Petals[I][K] = Mount(Petal,true);
			Rig->Petals[I][K]->bAffectDynamicIndirectLighting = false;
			Rig->Petals[I][K]->SetRelativeLocation(VanePivotCm(I,K));
		}
	}
	Rig->Move();
	Rig->Shell->RegisterComponent();
	if (Rig->PressureSkin())
	{
		Rig->PressureSkin()->RegisterComponent();
		for (int32 I=0; I<2; ++I)
		{
			Rig->Radiator(I)->RegisterComponent();
			Rig->Gate(I)->RegisterComponent();
			Rig->Bind(Rig->Radiator(I),Coolant,TEXT("MI_Wyv_Amber"));
			if (!FParse::Param(FCommandLine::Get(),TEXT("NoWyvernDuctLight")))
			{
				// Just inside the return on the pressure lip. Aim
				// aft and down across both impellers. The aperture
				// is dark in direct sun even with the doors open.
				const double Side=I ? 1. : -1.;
				Rig->Inlet[I].Focus(Hull,{518.1,Side*374.4,174.6},{411.8,Side*378.7,110.8},
					14.f,186.f,29.f,57.f,.37f,4920.f);
			}
		}
		for (auto& Wheel : Rig->Impellers) { if (Wheel.IsValid()) { Wheel->RegisterComponent(); } }
		UE_LOG(LogTemp,Display,TEXT("[Wyvern] Pressure skin installed, induction banks=2 radiators=2 impellers=%d"),
			Rig->Rotor(0) ? 4 : 0);
		Rig->BuildVeil(Hull);
	}
	if (Trim)
	{
		FSpaceWyvernAttitude::ConfigureInstrumentRaster(*Rig->Dash());
		Rig->Bridge->RegisterComponent();
		for (auto& Link : Rig->Pointers)
		{
			FSpaceWyvernAttitude::ConfigureInstrumentRaster(*Link.Get());
			Link->RegisterComponent();
		}
	}
	for (auto& Side : Rig->Petals)
	{
		for (auto& Link : Side) { Link->RegisterComponent(); }
	}
	if (Trim)
	{
		// (It took the shutters of both engines with it before: see Bound.)
		const struct { UStaticMeshComponent* Part; EChannel Light; const TCHAR *Says, *Paint; } Circuits[] = {
			{Rig->Dash(), Scale, TEXT("scale"), TEXT("MI_Wyv_Cool")}, {Rig->Dash(), Defog, TEXT("demister"), TEXT("MI_Wyv_Amber")}, {Rig->Dash(), Cabin, TEXT("cabin"), TEXT("MI_Wyv_Lock")},
			{Rig->Cursor(0), Scale, TEXT("port pointer"), TEXT("MI_Wyv_Cool")}, {Rig->Cursor(1), Scale, TEXT("starboard pointer"), TEXT("MI_Wyv_Cool")},
			{Rig->Cursor(0), Tips, TEXT("port tip"), TEXT("MI_Wyv_Amber")}, {Rig->Cursor(1), Tips, TEXT("starboard tip"), TEXT("MI_Wyv_Amber")}};
		for (const auto& Each : Circuits) { wyvern2::Bound(Rig->Bind(Each.Part,Each.Light,Each.Paint), TEXT("power and speed pointers"), Each.Says, Each.Paint); }
	}
	UE_LOG(LogTemp,Display,TEXT("[Wyvern] Swept airframe installed, exhaust shutters=4 flow indicators=%d"),
		Trim ? 2 : 0);
	return Rig;
}

void FSpaceWyvernAero::Remove()
{
	if (Veil.IsValid()) { Veil->DestroyComponent(); }
	if (Shell.IsValid()) { Shell->DestroyComponent(); }
	if (Skinning.IsValid()) { Skinning->DestroyComponent(); }
	for (auto& Panel : Panels) { if (Panel.IsValid()) { Panel->DestroyComponent(); } }
	for (auto& Shutter : Gates) { if (Shutter.IsValid()) { Shutter->DestroyComponent(); } }
	for (auto& Wheel : Impellers) { if (Wheel.IsValid()) { Wheel->DestroyComponent(); } }
	if (Bridge.IsValid()) { Bridge->DestroyComponent(); }
	for (auto& Link : Pointers) { if (Link.IsValid()) { Link->DestroyComponent(); } }
	for (auto& GlowLight : Spill) { GlowLight.Remove(); }
	for (auto& Light : Pocket) { Light.Remove(); }
	for (auto& Light : Inlet) { Light.Remove(); }
	for (auto& Side : Petals)
	{
		for (auto& Link : Side) { if (Link.IsValid()) { Link->DestroyComponent(); } }
	}
}

bool FSpaceWyvernAero::Bind(UStaticMeshComponent* Source, EChannel Circuit, FName Name)
{
	if (!Source) { return false; }
	for (int32 I=0; I<Source->GetNumMaterials(); ++I)
	{
		const auto* Material = Source->GetMaterial(I);
		if (!Material || Material->GetFName()!=Name) { continue; }
		auto& Light = Lamps[Circuit];
		if (Light.IsValid()) { Source->SetMaterial(I,Light.Get()); }
		else
		{
			Light = Source->CreateDynamicMaterialInstance(I);
			if (!Light.IsValid()) { return false; }
			Light->SetScalarParameterValue(TEXT("BaseColorScale"),.12f);
			Light->SetScalarParameterValue(TEXT("Roughness"),.59f);
		}
		return true;
	}
	return false;
}

void FSpaceWyvernAero::Illuminate(const ASpaceShip& Ship)
{
	if (!Bridge.IsValid()) { return; }
	const auto* Glass = Ship.GlassEquipment();
	const bool bHeater = Glass && Glass->Pane.Heater;
	const bool bPower = Ship.IsPowerPlantOnline() && !Ship.IsWrecked();
	const int32 Mode = bPower ? Ship.CabinLightMode() : 0;
	// Keep a dim task light available with the overheads out. Running
	// from the bus means red mode, power loss and the work-light CVar all
	// reach the hardware without changing exposure for exterior views.
	const FLinearColor Bounce = Mode==2 ? FLinearColor(1.f,.177f,.044f) : FLinearColor(.813f,.915f,1.f);
	const float Lumens = !bPower ? 0.f : Mode==2 ? 963.f : Mode==0 ? 1135.f : 3110.f;
	for (auto& Light : Pocket) { Light.Set(Bounce,Lumens); }
	const int32 State = bPower ? 1+Mode+(bHeater ? 4 : 0) : 0;
	if (State==LastPanel) { return; }
	LastPanel = State;
	const auto Emit = [this,bPower](EChannel Circuit, const FLinearColor& Tint, float Intensity)
	{
		if (auto* Light = Lamps[Circuit].Get())
		{
			Light->SetVectorParameterValue(TEXT("EmissiveColor"),Tint);
			Light->SetScalarParameterValue(TEXT("EmissiveStrength"),bPower ? Intensity : 0.f);
		}
	};
	const FLinearColor Warm(1.f,.229f,.049f);
	const FLinearColor White(.417f,.864f,1.f);
	Emit(Scale,Mode==2 ? Warm : White,Mode==2 ? 1110.f : 1500.f);
	Emit(Tips,wyvern2::Calm() ? wyvern2::WarmWhite : FLinearColor(1.f,.456f,.049f),1980.f);
	Emit(Cabin,Mode==2 ? Warm : FLinearColor(.059f,1.f,.581f),Mode==0 ? 0.f : 1960.f);
	Emit(Defog,Warm,bHeater ? 2620.f : 0.f);
}

void FSpaceWyvernAero::BuildVeil(UStaticMeshComponent& Hull)
{
	if (FParse::Param(FCommandLine::Get(),TEXT("NoWyvernVeil"))) { return; }
	const FString Package = TEXT("/Game/Art/Ships/V7/Wyvern/Refit/M_WyvernPressure");
	if (!FPackageName::DoesPackageExist(Package)) { return; }
	auto* Layer = LoadObject<UMaterialInterface>(nullptr,*(Package+TEXT(".M_WyvernPressure")));
	if (!Layer) { return; }
	using C = spaceflight::induction::Condensation;
	TArray<FVector> Vertices;
	TArray<FVector2D> Path;
	TArray<FVector2D> Span;
	TArray<int32> Index;
	Vertices.Reserve(C::Vertices);
	Path.Reserve(C::Vertices);
	Span.Reserve(C::Vertices);
	Index.Reserve(C::Triangles*3);
	const auto Append = [&](const C& Point, int32 U, int32 V, int32 Stride)
	{
		const auto& P = Point.PositionM;
		const int32 K = Vertices.Emplace(FVector(P.x,P.y,P.z)*100.);
		Path.Emplace(Point.Stream,Point.Across);
		Span.Emplace(Point.Side,Point.Crest);
		if (U>0 && V>0) { Index.Append({K-Stride-1,K-1,K,K,K-Stride,K-Stride-1}); }
	};
	for (int32 I=0; I<=C::Layers; ++I)
	{
		for (int32 J=0; J<=C::Sectors; ++J) { Append(C::Bow(I,J),I,J,C::Sectors+1); }
	}
	for (int32 Sign : {-1,1})
	{
		for (int32 I=0; I<=C::Bands; ++I)
		{
			for (int32 J=0; J<=C::Chords; ++J) { Append(C::Wing(Sign,I,J),I,J,C::Chords+1); }
		}
	}
	auto* Cloud = NewObject<UProceduralMeshComponent>(Hull.GetOwner());
	Cloud->SetupAttachment(&Hull);
	Cloud->SetMobility(EComponentMobility::Movable);
	Cloud->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Cloud->SetGenerateOverlapEvents(false);
	Cloud->SetCanEverAffectNavigation(false);
	Cloud->SetCastShadow(false);
	Cloud->bAffectDynamicIndirectLighting = false;
	Cloud->bAffectDistanceFieldLighting = false;
	Cloud->SetVisibility(false);
	Mist = UMaterialInstanceDynamic::Create(Layer,Cloud);
	Cloud->SetMaterial(0,Mist.Get());
	Cloud->CreateMeshSection_LinearColor(0,Vertices,Index,{},Path,Span,{},{},{},{},false,false);
	Cloud->RegisterComponent();
	Veil = Cloud;
}

void FSpaceWyvernAero::Condense(const ASpaceShip& Ship)
{
	if (!HasCondensation()) { return; }
	const auto& Loop = Ship.CoolingLoop();
	const float Gain = FMath::Clamp(WyvernPressureGain.GetValueOnGameThread(),0.f,2.f);
	bool bDraw = Gain*FMath::Max(Loop.Vapour,Loop.Sheet)>(bCloud ? .011 : .028) && !Ship.IsHidden();
	if (bDraw)
	{
		const auto* World = Ship.GetWorld();
		const auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		const auto* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
		if (Camera)
		{
			const auto Eye = Camera->GetCameraLocation();
			bDraw = FVector::DistSquared(Eye,Ship.GetActorLocation())<FMath::Square(22800.)
				&& !(PC->GetViewTarget()==&Ship && Ship.ShipViewBlendAlpha()<.32f)
				&& !Ship.IsInCabin(Ship.RidingLens(Eye));
		}
		else { bDraw = false; }
	}
	if (bDraw)
	{
		const auto& Flow = Ship.LeadingEdge();
		const FLinearColor Pressure(Loop.Vapour*Gain,Loop.Sheet*Gain,Loop.Pulse);
		const FLinearColor Sideslip(Flow.Slip*3.,Flow.Incidence*3.,0.);
		if (!bCloud || !Pressure.Equals(PriorPressure,.004f))
		{
			Mist->SetVectorParameterValue(TEXT("State"),Pressure);
			PriorPressure = Pressure;
			++Submissions;
		}
		if (!bCloud || !Sideslip.Equals(PriorAngles,.007f))
		{
			Mist->SetVectorParameterValue(TEXT("Advection"),Sideslip);
			PriorAngles = Sideslip;
		}
	}
	if (bCloud!=bDraw) { Veil->SetVisibility(bDraw); bCloud=bDraw; }
}

void FSpaceWyvernAero::MoveCooling(const spaceflight::induction::Circuit& Loop)
{
	using namespace spaceflight::induction;
	if (!PressureSkin()) { return; }
	// Ship-local transforms retain sub-centimetre precision on the other
	// side of a solar system. End stops always receive one last update.
	const double Aperture = Loop.Gate.Travel;
	// The stators remain visible without the optional impeller asset.
	// Keep the spool state even when the rotor is hidden inside a closed
	// inlet. Update only the short-range, unshadowed parts in view.
	if (Aperture>.11 && Loop.Rotor.TurnsPerSec>.001)
	{
		for (int32 I=0; I<4; ++I)
		{
			auto* Wheel = Rotor(I);
			if (Wheel && Wheel->WasRecentlyRendered(.29f))
			{
				Wheel->SetRelativeRotation(ImpellerTurn(I,Loop.Rotor.PhaseRad));
				++RotationChanges;
			}
		}
	}
	if (LastGate!=Aperture && (Aperture==0. || Aperture==1. || FMath::Abs(LastGate-Aperture)>.0018))
	{
		const FQuat Turn(FVector::RightVector,Aperture*GateDeg*RadPerDeg);
		if (auto* Top = Gate(0)) { Top->SetRelativeRotation(Turn); }
		if (auto* Bottom = Gate(1))
		{
			Bottom->SetRelativeRotation(FQuat(FVector::ForwardVector,UE_DOUBLE_PI)*Turn);
		}
		LastGate = Aperture;
		++CoolingChanges;
	}
	for (int32 I=0; I<2; ++I)
	{
		const double Angle = Loop.AngleRad(I);
		const bool bEnd = Loop.Panel[I].Travel==0. || Loop.Panel[I].Travel==1.;
		if (LastPanelRad[I]==Angle || (!bEnd && FMath::Abs(LastPanelRad[I]-Angle)<.00062)) { continue; }
		LastPanelRad[I] = Angle;
		if (auto* Wing = Radiator(I))
		{
			Wing->SetRelativeRotation(FQuat(FVector::ForwardVector,I ? Angle : UE_DOUBLE_PI-Angle));
			++CoolingChanges;
		}
	}
	if (auto* Material = Lamps[Coolant].Get())
	{
		const int32 Heat = FMath::RoundToInt(Loop.Coil*96.);
		if (Heat==LastCoil) { return; }
		LastCoil=Heat;
		const float Warm = static_cast<float>(Heat)/96.f;
		Material->SetVectorParameterValue(TEXT("EmissiveColor"),
			FLinearColor(1.f,.106f+.385f*Warm,.032f+.11f*Warm));
		Material->SetScalarParameterValue(TEXT("EmissiveStrength"),Warm*(2850.f+Warm*9250.f));
	}
}

double FSpaceWyvernAero::SweepErrorCm(const spaceflight::induction::Circuit& Loop) const
{
	using namespace spaceflight::induction;
	if (!PressureSkin() || !PressureSkin()->GetRelativeTransform().Equals(FTransform::Identity,.001)) { return 1.e6; }
	double Worst = 0.;
	for (int32 I=0; I<2; ++I)
	{
		if (!Radiator(I) || !Gate(I)) { return 1.e6; }
		const double A = Loop.AngleRad(I);
		const FVector Tip = Radiator(I)->GetRelativeTransform().TransformPosition(FVector(-192.,SpanM*100.,0.));
		const FVector Want = RadiatorPivot(I)+FVector(-192.,(I ? 1. : -1.)*FMath::Cos(A)*SpanM*100.,FMath::Sin(A)*SpanM*100.);
		Worst = FMath::Max(Worst,FVector::Distance(Tip,Want));
		const double T = GateDeg*Loop.Gate.Travel*RadPerDeg;
		const FVector Lip = Gate(I)->GetRelativeTransform().TransformPosition(FVector(0.,378.6,-42.8));
		const FVector Goal = GatePivot(I)+FVector(-42.8*FMath::Sin(T),I ? -378.6 : 378.6,
			(I ? 42.8 : -42.8)*FMath::Cos(T));
		Worst = FMath::Max(Worst,FVector::Distance(Lip,Goal));
	}
	return Worst;
}

void FSpaceWyvernAero::Move()
{
	for (int32 I=0; I<2; ++I)
	{
		const auto& Bank = Motion.Jets[I];
		// Skip sub-pixel movement between samples, then always converge at
		// the end stops. Motion itself stays continuous and unquantized.
		if (FMath::Abs(Sent[I]-Bank.Position)<.00044 &&
			(Sent[I]==Bank.Position || (Bank.Position>0. && Bank.Position<1.))) { continue; }
		Sent[I] = Bank.Position;
		++Traverses;
		const FQuat Angle(FVector::RightVector,Bank.Angle());
		if (auto* Top = Vane(I,0)) { Top->SetRelativeRotation(Angle,false,nullptr,ETeleportType::TeleportPhysics); }
		if (auto* Bottom = Vane(I,1))
		{
			Bottom->SetRelativeRotation(FQuat(FVector::ForwardVector,UE_DOUBLE_PI)*Angle,false,nullptr,ETeleportType::TeleportPhysics);
		}
		if (auto* Needle = Cursor(I))
		{
			Needle->SetRelativeLocation(CursorCm(I,Bank.PointerM()),false,nullptr,ETeleportType::TeleportPhysics);
		}
	}
}

bool FSpaceWyvernAero::Aligned() const
{
	if (!Shell.IsValid() || !Shell->GetRelativeTransform().Equals(FTransform::Identity,.001)) { return false; }
	for (int32 I=0; I<2; ++I)
	{
		const auto& Jet = Motion.Jets[I];
		if (Bridge.IsValid() && (!Cursor(I) || !Cursor(I)->GetRelativeLocation().Equals(CursorCm(I,Jet.PointerM()),.004)))
		{
			return false;
		}
		for (int32 K=0; K<2; ++K)
		{
			const auto* Gate = Vane(I,K);
			if (!Gate || !Gate->GetRelativeLocation().Equals(VanePivotCm(I,K),.001)) { return false; }
			const FVector Tip = Gate->GetRelativeTransform().TransformPosition(FVector(-91.8,0.,-35.7));
			const double Gap = (Tip.Z-100.*spaceflight::vane::PivotZM)*(K ? -1. : 1.);
			if (FMath::Abs(Gap-Jet.GapM()*100.)>.019) { return false; }
		}
	}
	return true;
}

void FSpaceWyvernAero::Tick(const ASpaceShip& Ship, const spaceflight::vane::Command& Pilot, double Dt)
{
	const double Start = bMeasure ? FPlatformTime::Seconds() : 0.;
	Motion.Tick(Dt,Pilot);
	Move();
	MoveCooling(Ship.CoolingLoop());
	Condense(Ship);
	Illuminate(Ship);
	if (PressureSkin())
	{
		// Bring up a cool inspection wash as the inlet opens. The
		// closed doors, closer to the lamp, use a lower level. Keep
		// a narrow bronze reflection on the seal in the parking bay.
		const auto& Loop=Ship.CoolingLoop();
		const float Gain=FMath::Clamp(WyvernDuctGain.GetValueOnGameThread(),0.f,2.f);
		const float Open=FMath::RoundToInt(Loop.Gate.Travel*54.)/54.f;
		const float Dark=FMath::RoundToInt(Loop.Vacuum*32.)/32.f;
		const float Closed=(Ship.IsEnginesOnline() ? 14300.f : 8800.f)*(1.f-.58f*Dark);
		const float Flux=Ship.IsPowerPlantOnline() && !Ship.IsWrecked() && Ship.WarpAmount()<=0.
			? Gain*FMath::Lerp(Closed,32800.f,Open) : 0.f;
		const auto Hue=FMath::Lerp(FLinearColor(1.f,.837f,.654f),FLinearColor(.672f,.877f,1.f),Open);
		for (auto& Light : Inlet) { Light.Set(Hue,Flux); }
	}
	// Small, unshadowed reflections on the ceramic blades. Quantising
	// their output suppresses continual changes at the speed limiter.
	for (int32 I=0; I<2; ++I)
	{
		const float Power = FMath::RoundToInt(Motion.Jets[I].Level*64.)/64.f;
		if (Power<=0.f && Spill[I].Output()==0.f) { continue; }
		const float Blue = static_cast<float>(Pilot.Boost);
		const float Vacuum = PressureSkin() ? static_cast<float>(Ship.CoolingLoop().Vacuum) : 0.f;
		Spill[I].Set(FLinearColor(.04f+.17f*Blue+.19f*Vacuum,.496f+.18f*Blue-.153f*Vacuum,1.f),Power*28640.f);
	}
	if (bMeasure)
	{
		const double Elapsed = (FPlatformTime::Seconds()-Start)*1000.;
		++Count;
		TotalMs += Elapsed;
		SlowestMs = FMath::Max(SlowestMs,Elapsed);
	}
}

