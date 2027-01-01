#include "SpaceWyvernNavigator.h"

#include "Components/StaticMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "SpaceAnimInstance.h"
#include "SpaceBattle.h"
#include "SpaceDayTrip.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceLandingLeg.h"
#include "SpaceMechAudio.h"
#include "SpaceNpcSchedule.h"
#include "SpacePaint.h"
#include "SpaceShip.h"
#include "SpaceWyvernSecond.h"
#include "SpaceShipReturn.h"
#include "SpaceWyvernHelm.h"

namespace
{
	namespace Seat = wyvern::navigator;
	constexpr double ParkTime=1.935;
	constexpr int32 LocalCrew=-7012;

	FVector WyvernAisleM()
	{
		const auto P = Seat::Sample(Seat::Phase::Ready,0.);
		return {P.RootX(),P.RootY(),0.};
	}

	// Same toe, pitch and hinge as the articulated ramp. Its outboard
	// walk-up trigger is 20 cm beyond the lip and stays fixed in the hull.
	FVector WyvernLipM(double SagDeg)
	{
		const auto Point = spaceflight::leg::RampToeM;
		const FVector Hinge(spaceflight::leg::RampHingeX,0.,0.);
		return Hinge + FRotator(SagDeg,0.,0.).RotateVector(FVector(Point.x,Point.y,Point.z)-Hinge);
	}

	bool CanExchange(const ASpaceShip& Craft,bool bQueue=false)
	{
		return Craft.IsLanded() && Craft.IsRampOpen() && Craft.IsRampGoingOpen() &&
			!Craft.AreDoorsLocked() && !Craft.IsWrecked() && (bQueue || !Craft.PilotChairMoving());
	}
}

TSharedPtr<FSpaceWyvernNavigator> FSpaceWyvernNavigator::Build(ASpaceShip& Ship,UStaticMeshComponent& Hull,
	UStaticMeshComponent& Pilot,TFunctionRef<UStaticMesh*(const TCHAR*)> Load,bool bLive)
{
	auto* Feet = Load(TEXT("nav_mount"));
	auto* Desk = Load(TEXT("nav_screen"));
	if (!Feet || !Desk || !Pilot.GetStaticMesh()) { return {}; }
	const auto Out = MakeShared<FSpaceWyvernNavigator>();
	Out->Craft = &Ship;
	const auto Part = [&Ship,&Hull](UStaticMesh* Mesh)
	{
		auto* Body = NewObject<UStaticMeshComponent>(&Ship);
		Body->SetupAttachment(&Hull);
		Body->SetMobility(EComponentMobility::Movable);
		Body->SetStaticMesh(Mesh);
		Body->SetCanEverAffectNavigation(false);
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->SetGenerateOverlapEvents(false);
		Body->SetCastShadow(false);
		Body->bAffectDynamicIndirectLighting = false;
		Body->bAffectDistanceFieldLighting = false;
		return Body;
	};
	Out->Mount = Part(Feet);
	Out->Cushion = Part(Pilot.GetStaticMesh());
	Out->Panel = Part(Desk);
	Out->Panel->SetRelativeLocation(FVector(611.6,-89.5,112.2));
	Out->Move();
	Out->Mount->RegisterComponent();
	Out->Cushion->RegisterComponent();
	Out->Panel->RegisterComponent();
	if (!bLive) { return Out; }

	// One live telltale across three meshes. Keep it separate from the
	// cargo door circuit, which also uses the yard's green lock lens.
	static const FName LockLens(TEXT("MI_Wyv_Lock"));
	static const FName MapLight(TEXT("MI_Wyv_Lamp"));
	for (auto* PartMesh : {Out->Chair(),Out->Desk(),Out->Tablet()})
	{
		for (int32 I=0; I<PartMesh->GetNumMaterials(); ++I)
		{
			const UMaterialInterface* Material=PartMesh->GetMaterial(I);
			if (!Material) { continue; }
			if (Material->GetFName()==MapLight)
			{
				Out->ReadingLens=PartMesh->CreateDynamicMaterialInstance(I);
				continue;
			}
			if (Material->GetFName()!=LockLens) { continue; }
			if (Out->Indicator.IsValid()) { PartMesh->SetMaterial(I,Out->Indicator.Get()); }
			else { Out->Indicator=PartMesh->CreateDynamicMaterialInstance(I); }
		}
	}
	Out->bLitReader = !FParse::Param(FCommandLine::Get(),TEXT("NoWyvernReading"));
	if (Out->bLitReader)
	{
		// The shaded lens and the cyan strip in the port jamb bracket
		// the reader. Aim inward so neither washes the pilot windscreen.
		Out->Lamp.Focus(Hull,{595.,-66.,151.4},{554.,-76.,114.},11.f,137.f,29.f,67.f,.31f);
		Out->Rim.Focus(Hull,{516.,-124.,130.},{553.,-75.,116.},13.f,144.f,23.f,62.f,.24f);
		// The diffuse source sits behind the chart by its half-width to
		// avoid a hotspot when fingertips come into contact. It turns
		// with the reader. The case still gets a separate return from
		// the dashboard on its other side.
		Out->ReaderFill.Focus(*Out->Tablet(),{16.2,0.,14.8},{-56.,9.,1.},19.f,108.f,33.f,72.f,.145f);
		Out->ReaderSpill.Focus(Hull,{649.,-65.,146.7},{611.,-87.,129.},15.f,93.f,29.f,66.f,.24f);
	}
	else
	{
		Out->Lamp.Build(Hull,FVector(597.,-65.3,151.1),8.5f,98.f,16.f);
		Out->ReaderSpill.Build(Hull,FVector(649.,-80.7,146.7),12.f,69.f,9.f);
	}
	auto* Face = NewObject<USpaceDiegeticScreenComponent>(&Ship);
	Out->Reader = Face;
	Face->SetupAttachment(Out->Tablet());
	Face->SetMobility(EComponentMobility::Movable);
	Face->SetRelativeLocationAndRotation(FVector(-3.02,0.,16.8),FRotator(0.,180.,0.));
	Face->RegisterComponent();
	Face->InitializeScreen(FVector2D(41.8,23.6),FIntPoint(896,504));
	const TWeakPtr<FSpaceWyvernNavigator> Weak = Out;
	Face->ConfigureCustom([Weak](const FSpacePaint* Paint,const FString&,TArray<FSpaceScreenButton>&)
	{
		if (Paint && Paint->Canvas)
		{
			if (const auto Target = Weak.Pin()) { Target->Draw(*Paint); }
		}
	});
	Face->SetPowered(false);
	UE_LOG(LogTemp,Display,TEXT("[Wyvern] Port navigator installed with folding route reader"));
	return Out;
}

void FSpaceWyvernNavigator::ClearReservation()
{
	if (Claimed()) { Craft->ShipSmartObjects().ReleaseClaim(Handle,bLocal ? LocalCrew : Runner.Person()); }
	Handle = Slot = INDEX_NONE;
	bLocal=false;
	bCrew=false;
	Log.Reset();
	Guest.Reset();
}

void FSpaceWyvernNavigator::Remove()
{
	ClearReservation();
	Runner.Reset();
	ReaderFill.Remove();
	Rim.Remove();
	if (Reader.IsValid()) { Reader->DestroyComponent(); }
	if (Cushion.IsValid()) { Cushion->DestroyComponent(); }
	if (Panel.IsValid()) { Panel->DestroyComponent(); }
	if (Mount.IsValid()) { Mount->DestroyComponent(); }
	Lamp.Remove();
	ReaderSpill.Remove();
}

bool FSpaceWyvernNavigator::Claimed() const
{
	return Craft.IsValid() && Craft->ShipSmartObjects().HoldsSlot(Slot,Handle,bLocal ? LocalCrew : Runner.Person());
}

bool FSpaceWyvernNavigator::InRegister() const
{
	if (!Claimed() || !Chair() || !Tablet()) { return false; }
	const auto P=Runner.Read();
	FSpaceSmartObjectClaim Current;
	return Craft->ShipSmartObjects().GetSlotInfo(Slot,Current) && Current.bHasSeatHip
		&& Current.SeatHipWorldCm.Equals(Craft->FromShipM({Seat::SeatX,Seat::SeatY,.48}),1.5)
		&& Chair()->GetRelativeLocation().Equals(FVector(P.Seat.X,P.Seat.Y,0.)*100.,.01)
		&& FMath::Abs(Chair()->GetRelativeRotation().Yaw-P.Seat.Yaw)<.01
		&& Tablet()->GetRelativeRotation().Quaternion().Equals(
			FQuat(FVector::RightVector,FMath::DegreesToRadians(P.Panel)),.0001);
}

void FSpaceWyvernNavigator::Move()
{
	const auto P=Runner.Read();
	if (Cushion.IsValid() && (P.Seat.Yaw!=LastYaw || P.Seat.Y!=LastY))
	{
		Cushion->SetRelativeLocationAndRotation(FVector(P.Seat.X,P.Seat.Y,0.)*100.,FRotator(0.,P.Seat.Yaw,0.));
		LastYaw=P.Seat.Yaw;
		LastY=P.Seat.Y;
	}
	if (Panel.IsValid() && P.Panel!=LastPanel)
	{
		Panel->SetRelativeRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(P.Panel)));
		LastPanel=P.Panel;
	}
}

void FSpaceWyvernNavigator::Signal(bool bBus,bool bRed)
{
	const bool bBusy=Craft->NavigatorSeatOccupied();
	const bool bSecure=bBusy && (Runner.Person()==INDEX_NONE || Runner.State()==Seat::Phase::Seated);
	const int32 Code=!bBus ? 0 : bSecure ? Log.Read().Confirm>.57 ? 4 : 3 :
		Runner.Person()!=INDEX_NONE || Runner.InAisle() ? 2 : 1;
	const bool bCabin=Craft->CabinLightMode()!=0;
	const FLinearColor Glow=bRed ? FLinearColor(1.f,.204f,.047f) : FLinearColor(1.f,.873f,.723f);
	const float Output=bLitReader
		? !bBus ? 0.f : bRed ? 430.f : bBusy ? (bCabin ? 6270.f : 1530.f) : bCabin ? 755.f : 0.f
		: !bBus ? 0.f : bRed ? 510.f : bBusy ? (bCabin ? 4950.f : 2060.f) : bCabin ? 1480.f : 0.f;
	Lamp.Set(Glow,Output);
	const int32 Key=Code+(bRed ? 8 : 0)+(bCabin ? 16 : 0)+(bBusy ? 32 : 0);
	if (Key==LastIndication) { return; }
	LastIndication=Key;
	const FLinearColor Colors[]={
		FLinearColor::Black,FLinearColor(.19f,.53f,.8f),FLinearColor(1.f,.28f,.014f),
		FLinearColor(.105f,1.f,.49f),FLinearColor(.66f,.93f,1.f)
	};
	constexpr float Bright[]={0.f,235.f,1260.f,950.f,2100.f};
	static const FName Tint(TEXT("EmissiveColor"));
	static const FName Strength(TEXT("EmissiveStrength"));
	if (Indicator.IsValid())
	{
		Indicator->SetVectorParameterValue(Tint,Colors[Code]);
		Indicator->SetScalarParameterValue(Strength,Bright[Code]*(bRed ? .24f : 1.f));
	}
	if (ReadingLens.IsValid())
	{
		ReadingLens->SetVectorParameterValue(Tint,Glow);
		ReadingLens->SetScalarParameterValue(Strength,.36f*Output);
	}
}

void FSpaceWyvernNavigator::Tick(double Dt,const FVector& EyeCm)
{
	if (!HasReader() || !Craft.IsValid()) { return; }
	if (Handle!=INDEX_NONE && (!Claimed() || Craft->IsWrecked()))
	{
		ClearReservation();
		Runner.Reset();
	}
	const bool bBus=Craft->IsPowerPlantOnline() && !Craft->IsWrecked() && !Craft->IsHidden();
	if (Runner.Person()!=INDEX_NONE)
	{
		const auto* Route=Craft->SurfaceRoute();
		Seat::Instruments Reading;
		Reading.Seated=Runner.State()==Seat::Phase::Seated;
		Reading.Power=bBus;
		Reading.Parked=Craft->IsLanded();
		Reading.Sealed=Craft->IsRampShut() && Craft->IsEnginesOnline();
		Reading.Guided=Route && Route->Live();
		Reading.Approach=Craft->IsAutoLanding();
		Reading.PilotLooking=Craft->HasPilot() && Craft->IsLookingAft();
		Reading.Watch=Craft->NavigatorIsCrew();
		Reading.Terrain=Craft->GroundProfile().Warning!=spaceflight::profile::Alert::Clear;
		Reading.SpeedMps=Craft->Velocity().Size()*.01;
		Reading.Density=Craft->Handling().Density;
		Reading.Sheath=Craft->LeadingEdge().Sheath;
		SpaceSeatedLife::FInput Now;
		Now.Pilot=Craft->HasPilot();
		Now.Busy=!Log.HandClear();
		double FoeCm=0.;
		Now.Alert=Craft->Fight() && !Craft->IsLanded() && Craft->Fight()->Nearest(Craft->GetActorLocation(),&FoeCm) && FoeCm<2.e6;
		if (Reading.Seated) { Manner=Life.Step(Dt,Now); }
		if (Log.Step(Dt,Reading))
		{
			SpaceMechAudio::PlayOneShot(Craft->GetWorld(),ESpaceMechSound::ElevatorLatch,LogTabCm(),.125f,1.74f);
		}
	}
	if (Runner.InAisle() && !Craft->PilotChairMoving())
	{
		const auto Before=Runner.Read();
		// The empty pilot chair normally faces into the aisle. While
		// leaving, wait until it is out of knee range before swinging.
		const bool bYielding=YieldSec>0. && YieldSec<ParkTime;
		if (Runner.State()!=Seat::Phase::Leaving || (!bYielding && Log.HandClear())) { Runner.Tick(Dt); }
		const auto After=Runner.Read();
		if ((Before.Seat.Drive<.001)!=(After.Seat.Drive<.001))
		{
			const bool bStop=After.Seat.Drive<.001;
			SpaceMechAudio::PlayOneShot(Craft->GetWorld(),bStop ? ESpaceMechSound::ShipGearLock : ESpaceMechSound::ElevatorLatch,
				Chair()->GetComponentLocation(),.28f,bStop ? 1.52f : 1.31f);
		}
	}
	Move();
	const bool bRed=Craft->CabinLightMode()==2 || (Craft->IsAlarmed() && !wyvern2::Calm());
	Signal(bBus,bRed);
	const bool bPowered=bBus && LastPanel<78.;
	if (bLit!=bPowered)
	{
		bLit=bPowered;
		Reader->SetPowered(bLit);
	}
	// Reading face points away from the pilot. Keep the pooled texture
	// only when a viewer can actually see the screen or is beside it.
	const auto* Controller=Craft->GetWorld()->GetFirstPlayerController();
	const FVector Viewer=Controller && Controller->PlayerCameraManager && Controller->GetViewTarget()!=Craft.Get()
		? Craft->RidingLens(Controller->PlayerCameraManager->GetCameraLocation()) : EyeCm;
	const FVector Relative=Viewer-Reader->GetComponentLocation();
	// Fade out through the hatch or the stow cycle. The extra source
	// never casts a shadow or contributes to canopy translucency.
	const double FromBack = -Relative.Dot(Reader->GetForwardVector());
	const double Weight = bBus ? FMath::SmoothStep(4.,43.,FromBack)*(1.-FMath::SmoothStep(235.,389.,Relative.Size()))
		*(1.-FMath::SmoothStep(16.,78.,LastPanel)) : .0;
	const float Spill = bLitReader ? bRed ? 175.f : Craft->CabinLightMode()==0 ? 218.f : 2270.f
		: bRed ? 265.f : Craft->CabinLightMode()==0 ? 370.f : 2030.f;
	ReaderSpill.Set(bRed ? FLinearColor(1.f,.171f,.059f) : FLinearColor(.559f,.817f,1.f),static_cast<float>(Weight)*Spill);
	if (bLitReader)
	{
		const float Close = bBus ? static_cast<float>(1.-FMath::SmoothStep(320.,580.,Relative.Size())) : 0.f;
		const float Deployed = static_cast<float>(1.-FMath::SmoothStep(11.,57.,LastPanel));
		const bool bDark = Craft->CabinLightMode()==0;
		const float Map = bRed ? 208.f : bDark ? 480.f : 2180.f;
		const float Rail = bRed ? 245.f : bDark ? 275.f : 3570.f;
		const FLinearColor Night(1.f,.175f,.057f);
		ReaderFill.Set(bRed ? Night : FLinearColor(.537f,.774f,1.f),Close*Deployed*Map);
		Rim.Set(bRed ? Night : FLinearColor(.386f,.729f,1.f),Close*Deployed*Rail);
	}
	const bool bVisible=bPowered && Relative.SizeSquared()<FMath::Square(1150.) &&
		Relative.Dot(Reader->GetForwardVector())>-50.;
	if (bVisible || bAwake)
	{
		Reader->TickScreen(Dt,bVisible ? Viewer : Reader->GetComponentLocation()+FVector(4000.,0.,0.));
		bAwake=bVisible;
	}
}

FVector FSpaceWyvernNavigator::LogTabCm() const
{
	if (!Reader.IsValid()) { return FVector::ZeroVector; }
	const FVector2D Size=Reader->PhysicalSizeCm();
	return Reader->GetComponentTransform().TransformPosition(
		FVector(0.,(.5-Seat::TabU)*Size.X,(.5-Seat::TabV)*Size.Y));
}

void FSpaceWyvernNavigator::Draw(const FSpacePaint& Pen) const
{
	if (!Craft.IsValid()) { return; }
	const auto* Route=Craft->SurfaceRoute();
	const bool bGuide=Route && Route->Live();
	const bool bRed=Craft->CabinLightMode()==2;
	const bool bParked=Craft->IsLanded();
	const auto& Handling=Craft->Handling();
	const auto State=Log.Read();
	const bool bAlert=Craft->GroundProfile().Warning!=spaceflight::profile::Alert::Clear;
	const bool bAir=Handling.Density>.001;
	const bool bRoute=bGuide && !bParked;
	const auto ShipLocal=Craft->GetActorQuat().Inverse();
	const auto Project=[](const FVector& In) { return FVector2D(In.Y,-In.X); };
	const FVector Motion=ShipLocal.RotateVector(Craft->Velocity()*.01);
	const FVector Wind(Handling.WindMps.x,Handling.WindMps.y,Handling.WindMps.z);
	const FVector2D Line=bRoute ? FVector2D(Route->Chart.AlongM.Y,-Route->Chart.AlongM.X) :
		Project(bParked ? Wind : Motion);
	const FLinearColor Back(.004f,.009f,.016f), Rule(.062f,.105f,.134f), Bright(.83f,.926f,.95f);
	const FLinearColor Cyan=bRed ? FLinearColor(1.f,.344f,.124f) : FLinearColor(.152f,.887f,.974f);
	const FLinearColor Muted(.409f,.558f,.62f), Amber(1.f,.525f,.152f);
	using Ink = FSpacePaint;
	Pen.Rect(0,0,896,504,Back);
	Pen.Rect(26,22,8,33,Cyan);
	Pen.Text(TEXT("P02   NAV"),50,22,32,Bright,Ink::Left,Ink::Bold,54);
	const int32 Elapsed=FMath::FloorToInt(Log.FlyingSeconds());
	Pen.Text(FString::Printf(TEXT("%02d:%02d:%02d"),Elapsed/3600,Elapsed/60%60,Elapsed%60),246,24,27,Cyan,Ink::Left,Ink::Mono);
	const FString Name=Guest.ToUpper().Left(26);
	Pen.Text(Name,869,23,27.f*FMath::Min(1.f,441.f/FMath::Max(1.f,Pen.Measure(Name,27,Ink::Bold))),Muted,Ink::Right,Ink::Bold);
	Pen.Rect(26,73,844,3,Rule);
	Pen.Text(bRoute ? Route->Chart.Destination.ToUpper().Left(21) :
		bParked ? TEXT("WIND OVER DECK") : TEXT("VELOCITY"),26,100,29,Cyan,Ink::Left,Ink::Bold);
	const double Range=bRoute ? Route->Chart.Guidance.RangeM : 0.;
	const FString Value=bRoute ? (Range>=1000. ? FString::Printf(TEXT("%.1f km"),Range*.001)
		: FString::Printf(TEXT("%.0f m"),Range)) : FString::Printf(TEXT("%.1f m/s"),bParked ? Wind.Size2D() : Motion.Size());
	Pen.Text(Value,23,136,54,Bright,Ink::Left,Ink::Mono);
	Pen.Line(26,212,435,212,Rule,3.f);
	const auto Row=[&Pen,Muted,Bright](float Y,const TCHAR* Key,const FString& Content)
	{
		Pen.Text(Key,26,Y,23,Muted,Ink::Left,Ink::Bold,32);
		Pen.Text(Content,436,Y,27,Bright,Ink::Right,Ink::Mono);
	};
	if (bRoute)
	{
		const auto& Guide=Route->Chart.Guidance;
		Row(235,TEXT("CLOSING"),FString::Printf(TEXT("%+.0f m/s"),Guide.ClosingMps));
		Row(289,TEXT("PROFILE"),FString::Printf(TEXT("%.0f m/s"),Guide.TargetMps));
		Row(343,TEXT("CLIMB"),FString::Printf(TEXT("%+.1f m/s"),Guide.ClimbMps));
	}
	else if (bParked)
	{
		Row(235,TEXT("ALTITUDE"),FString::Printf(TEXT("%.0f m"),Craft->AltitudeM()));
		Row(289,TEXT("RAMP"),Craft->IsRampShut() ? TEXT("SHUT") : Craft->IsRampOpen() ? TEXT("OPEN") : TEXT("MOVING"));
		if (Elapsed>0) { Row(343,TEXT("PEAK SPEED"),FString::Printf(TEXT("%.0f m/s"),Log.PeakMps())); }
		else { Row(343,TEXT("ENGINES"),Craft->IsEnginesOnline() ? TEXT("ON") : TEXT("OFF")); }
	}
	else
	{
		Row(235,TEXT("ALTITUDE"),FString::Printf(TEXT("%.0f m"),Craft->AltitudeM()));
		Row(289,TEXT("DRIFT"),FString::Printf(TEXT("%+.1f m/s"),Motion.Y));
		Row(343,bAir ? TEXT("WING") : TEXT("BOOST"),FString::Printf(TEXT("%.0f%%"),100.*(bAir ? Handling.Wing : Handling.Reserve)));
	}
	// Nose-up plan. White chevron is the vessel, cyan diamond is the
	// selected reference. The amber cross is a projected stop point.
	const FVector2D Centre(677.,247.);
	Pen.Arc(Centre.X,Centre.Y,144.f,Rule,3.f);
	Pen.Arc(Centre.X,Centre.Y,72.f,Rule,2.f);
	for (int32 I=0; I<36; ++I)
	{
		const double A=I*UE_DOUBLE_PI/18.;
		const FVector2D Along(FMath::Cos(A),FMath::Sin(A));
		Pen.Line(Centre+Along*(I%3 ? 135. : 126.),Centre+Along*144.,I%3 ? Rule : Muted,3.f);
	}
	Pen.Line(Centre+FVector2D(-10.,6.),Centre-FVector2D(0.,13.),Bright,4.f);
	Pen.Line(Centre+FVector2D(10.,6.),Centre-FVector2D(0.,13.),Bright,4.f);
	if (Line.Size()>.01)
	{
		const FVector2D Axis=Line.GetSafeNormal();
		const FVector2D Side(Axis.Y,-Axis.X);
		const FVector2D To=Centre+Axis*116.;
		Pen.Line(Centre+Axis*21.,To-Axis*12.,Cyan,3.f);
		for (double S : {-1.,1.})
		{
			Pen.Line(To+Axis*12.,To+Side*(S*11.),Cyan,4.f);
			Pen.Line(To-Axis*12.,To+Side*(S*11.),Cyan,4.f);
		}
		if (bRoute)
		{
			const FVector2D Stop(Route->Chart.StopM.Y,-Route->Chart.StopM.X);
			const FVector2D Mark=Centre+Stop*(116./FMath::Max(Line.Size(),Stop.Size()));
			Pen.Line(Mark-FVector2D(9.,0.),Mark+FVector2D(9.,0.),Amber,4.f);
			Pen.Line(Mark-FVector2D(0.,9.),Mark+FVector2D(0.,9.),Amber,4.f);
		}
	}
	Pen.Rect(26,418,844,3,Rule);
	Pen.Text(bAlert ? TEXT("TERRAIN") : bRoute ? Route->Chart.Instruction() : bParked ? TEXT("ON STAND") :
		Craft->LeadingEdge().Sheath>.17 ? TEXT("HEAT RISE") : bAir ? TEXT("ATMOSPHERE") : TEXT("VACUUM"),
		26,443,27,bAlert || (bRoute && Route->Chart.Urgent()) ? Amber : Cyan,Ink::Left,Ink::Bold);
	using Leg=Seat::Leg;
	const TCHAR* Stage=TEXT("STANDBY");
	switch (State.Current)
	{
		case Leg::OnBoard: Stage=TEXT("SIGN IN"); break;
		case Leg::Depart: Stage=TEXT("DEPART"); break;
		case Leg::Air: Stage=TEXT("AIR"); break;
		case Leg::Vacuum: Stage=TEXT("SPACE"); break;
		case Leg::Entry: Stage=TEXT("ENTRY"); break;
		case Leg::Route: Stage=TEXT("ROUTE"); break;
		case Leg::Final: Stage=TEXT("FINAL"); break;
		case Leg::Park: Stage=TEXT("ARRIVE"); break;
		default: break;
	}
	const bool bPending=State.Pending();
	const auto& Colour=bPending ? Amber : Cyan;
	Pen.Text(FString::Printf(TEXT("LOG  %02d"),State.Marks),596,445,24,Muted,Ink::Right,Ink::Mono);
	Pen.Rect(623,430,246,52,State.Confirm>.55 ? Cyan : Rule);
	Pen.Rect(623,430,6,52,Colour);
	Pen.Text(State.Confirm>.55 ? TEXT("RECORDED") : Stage,746,442,25,State.Confirm>.55 ? Back : Colour,Ink::Centre,Ink::Bold,54);
	if (State.Confirm>0.)
	{
		Pen.Arc(746.f,456.f,32.f-17.f*static_cast<float>(State.Confirm),Bright,1.6f);
	}
}

bool ASpaceShip::NavigatorRouteCm(TArray<FVector>& Out) const
{
	Out.Reset();
	if (!WyvernNavigator || !WyvernNavigator->HasReader() || !CanExchange(*this,true)) { return false; }
	const auto& Spec=Class();
	const auto Walk=Spec.Walk(Spec.BoardM,Spec.StandBySeatM);
	const FVector Aisle=WyvernAisleM();
	const FVector Lip=WyvernLipM(RampSagDeg);
	Out.Add(FromShipM(Lip));
	// Follow the declared walk graph up to the pilot's station. Divert
	// the last 1.08 m to the open swivel instead of doubling back.
	for (const auto& Point : Walk)
	{
		if (Point.X>Lip.X+.05 && Point.X<Aisle.X-.1)
		{
			Out.Add(FromShipM(Point));
		}
	}
	if (Out.Num()<3)
	{
		Out.Reset();
		return false;
	}
	Out.Add(FromShipM(Aisle));
	return true;
}

FVector ASpaceShip::NavigatorWaveCm() const
{
	return FromShipM(WyvernLipM(RampSagDeg)+FVector(-1.05,-1.72,0.));
}

FVector ASpaceShip::NavigatorAisleCm() const { return FromShipM(WyvernAisleM()); }
int32 ASpaceShip::NavigatorPerson() const { return WyvernNavigator ? WyvernNavigator->Runner.Person() : INDEX_NONE; }
bool ASpaceShip::NavigatorSeatOccupied() const
{
	return NavigatorPerson()!=INDEX_NONE || ShipSmartObjectRegistry.IsSlotClaimed(PortSlot);
}
bool ASpaceShip::NavigatorReady(int32 PersonId) const
{
	return WyvernNavigator && WyvernNavigator->Runner.Ready(PersonId)
		&& (Pilot || (ChairMotion.Yaw<.1 && ChairMotion.X>6.71));
}
bool ASpaceShip::NavigatorSeated(int32 PersonId) const { return WyvernNavigator && WyvernNavigator->Runner.Seated(PersonId); }
bool ASpaceShip::NavigatorInTransit() const
{
	if (NavigatorPerson()==INDEX_NONE || NavigatorSeated(NavigatorPerson())) { return false; }
	// A guest holds her on the ground until they are strapped in. Crew hold her only while the chair is carrying them.
	return !WyvernNavigator->bCrew || WyvernNavigator->Pose().Rider;
}

const TCHAR* ASpaceShip::NavigatorStatus() const
{
	if (!WyvernNavigator) { return TEXT(""); }
	switch (WyvernNavigator->Step())
	{
	case Seat::Phase::Held: return TEXT("P02 BOARDING");
	case Seat::Phase::Opening:
	case Seat::Phase::Ready: return TEXT("P02 AT AISLE");
	case Seat::Phase::Boarding: return TEXT("P02 TAKING SEAT");
	case Seat::Phase::Seated: return TEXT("P02 SECURE");
	case Seat::Phase::Leaving:
	case Seat::Phase::Clear: return TEXT("P02 DISEMBARKING");
	default: return NavigatorSeatOccupied() ? TEXT("P02 CREW") : TEXT("P02 EMPTY");
	}
}
bool ASpaceShip::NavigatorInAisle() const
{
	return WyvernNavigator && (WyvernNavigator->Runner.InAisle() || WyvernNavigator->YieldSec>0.);
}

void ASpaceShip::YieldPilotAisle(double Dt)
{
	// At 169 degrees the P01 armrest cuts the available radius for P02
	// down to 15 cm. Move the empty chair clear before waving anyone in.
	auto& Rig=*WyvernNavigator;
	if (Pilot || bMovingChair || !WyvernChair) { Rig.YieldSec=0.; return; }
	const bool bOut=Rig.Runner.InAisle();
	if (Rig.YieldSec<=0. && (!bOut || ChairMotion.Yaw<168.)) { return; }
	const double Step=FMath::Clamp(Dt,0.,1./12.);
	const double NewClock=FMath::Clamp(Rig.YieldSec+(bOut ? Step : -Step),0.,ParkTime);
	if (Rig.YieldSec==NewClock) { return; }
	const bool bBegin=Rig.YieldSec<=0. || Rig.YieldSec>=ParkTime;
	Rig.YieldSec=NewClock;
	ChairMotion=wyvern::chair::Sample(ParkTime-NewClock,true);
	PositionPilotChair();
	if (bBegin || NewClock==0. || NewClock==ParkTime)
	{
		SpaceMechAudio::PlayOneShot(GetWorld(),bBegin ? ESpaceMechSound::ElevatorLatch : ESpaceMechSound::ShipGearLock,
			WyvernChair->GetComponentLocation(),.27f,bBegin ? 1.16f : 1.37f);
	}
}

// The report gives the port station two roles. A local operator,
// traveller or hired crewmate must all hold that same physical seat.
bool ASpaceShip::PortPostOpen(const FString& Post) const
{
	if (!WyvernNavigator || Post!=TEXT("copilot")) { return true; }
	return PortSlot!=INDEX_NONE && !NavigatorSeatOccupied() && !NavigatorInAisle();
}

bool ASpaceShip::TakePortPost(const FString& Post)
{
	if (!WyvernNavigator || Post!=TEXT("copilot")) { return true; }
	if (!PortPostOpen(Post)) { return false; }
	auto& Rig=*WyvernNavigator;
	FSpaceSmartObjectClaim Ticket;
	if (!ShipSmartObjectRegistry.ClaimSlotById(PortSlot,LocalCrew,Ticket,true)) { return false; }
	Rig.Handle=Ticket.ClaimHandle;
	Rig.Slot=Ticket.SlotId;
	Rig.bLocal=true;
	return true;
}

void ASpaceShip::ReturnPortPost(FVector& StandM)
{
	if (!WyvernNavigator || !WyvernNavigator->bLocal) { return; }
	WyvernNavigator->ClearReservation();
	StandM=FVector(5.19,.055,0.);
}

bool ASpaceShip::ReserveNavigator(int32 PersonId,const FString& DisplayName,bool bHoldAisle)
{
	if (PersonId<0 || !WyvernNavigator || !WyvernNavigator->HasReader() || WyvernNavigator->bLocal ||
		WyvernNavigator->Step()!=Seat::Phase::Empty || !CanExchange(*this,true)) { return false; }
	if (!LastShipSmartObjectsXf.Equals(GetActorTransform(),.001)) { RefreshShipSmartObjectTransforms(); }
	FSpaceSmartObjectClaim Ticket;
	if (!ShipSmartObjectRegistry.ClaimSlotById(PortSlot,PersonId,Ticket,false)) { return false; }
	auto& Rig=*WyvernNavigator;
	if (!Rig.Runner.Reserve(PersonId,bHoldAisle))
	{
		ShipSmartObjectRegistry.ReleaseClaim(Ticket.ClaimHandle,PersonId);
		return false;
	}
	Rig.Handle=Ticket.ClaimHandle;
	Rig.Slot=Ticket.SlotId;
	Rig.Guest=DisplayName;
	DepartureSec=0.;
	return true;
}

bool ASpaceShip::ApproachNavigator(int32 PersonId)
{
	return WyvernNavigator && CanExchange(*this,true) && WyvernNavigator->Claimed()
		&& WyvernNavigator->Runner.Approach(PersonId);
}

bool ASpaceShip::BoardNavigator(int32 PersonId)
{
	return NavigatorReady(PersonId) && CanExchange(*this) && WyvernNavigator->Claimed() && WyvernNavigator->Runner.Board(PersonId);
}

bool ASpaceShip::StandNavigator(int32 PersonId)
{
	return WyvernNavigator && CanExchange(*this) && WyvernNavigator->Claimed() && WyvernNavigator->Runner.StandUp(PersonId);
}

bool ASpaceShip::ReleaseNavigator(int32 PersonId)
{
	if (!WyvernNavigator || NavigatorPerson()!=PersonId || PersonId==INDEX_NONE || WyvernNavigator->Pose().Rider)
	{
		return false;
	}
	WyvernNavigator->ClearReservation();
	return WyvernNavigator->Runner.Release(PersonId);
}

bool ASpaceShip::ForceReleaseNavigator(int32 PersonId)
{
	if (!WyvernNavigator || !WyvernNavigator->Runner.Reserved(PersonId)) { return false; }
	if (!WyvernNavigator->Pose().Rider) { return ReleaseNavigator(PersonId); }
	// EndPlay and invalidated actors cannot complete a sit-out take.
	// Drop only the exact guest's lease. An empty pilot seat still has
	// to return to its walk-up detent before it can be used again.
	WyvernNavigator->ClearReservation();
	WyvernNavigator->Runner.Reset();
	WyvernNavigator->Move();
	return true;
}

bool ASpaceShip::NavigatorIsCrew() const { return WyvernNavigator && WyvernNavigator->bCrew; }

bool ASpaceShip::CrewNavigator(int32 PersonId,const FString& DisplayName,int32 HeldClaim,int32 HeldBy,bool bWant,bool bAtAisle)
{
	if (PersonId<0 || !WyvernNavigator || !WyvernNavigator->HasReader() || WyvernNavigator->bLocal || IsWrecked()) { return false; }
	auto& Rig=*WyvernNavigator;
	if (!Rig.Runner.Reserved(PersonId))
	{
		if (!bWant || Rig.Step()!=Seat::Phase::Empty) { return false; }
		// The watch bill may have written them down for it already. Anyone else's name there stands.
		if (ShipSmartObjectRegistry.IsSlotClaimed(PortSlot) && !ShipSmartObjectRegistry.HoldsSlot(PortSlot,HeldClaim,HeldBy)) { return false; }
		if (Rig.Runner.Reserve(PersonId)) { Rig.bCrew=true; Rig.Guest=DisplayName; }
		return false;
	}
	switch (Rig.Step())
	{
	case Seat::Phase::Held:
		Rig.Runner.Approach(PersonId);
		break;
	case Seat::Phase::Opening:
	case Seat::Phase::Ready:
		if (!bWant) { ReleaseNavigator(PersonId); return false; }
		if (bAtAisle && NavigatorReady(PersonId) && !PilotChairMoving()) { Rig.Runner.Board(PersonId); }
		break;
	case Seat::Phase::Seated:
		if (!bWant) { Rig.Runner.StandUp(PersonId); }
		break;
	case Seat::Phase::Clear:
		ReleaseNavigator(PersonId);
		return false;
	default:
		break;
	}
	return Rig.Pose().Rider;
}

bool ASpaceShip::NavigatorRoot(int32 PersonId,FTransform& OutWorld) const
{
	if (!WyvernNavigator || !WyvernNavigator->Runner.Reserved(PersonId)) { return false; }
	const auto P=WyvernNavigator->Pose();
	if (!P.Rider) { return false; }
	OutWorld=FTransform(GetActorQuat()*FRotator(0.,P.Seat.BodyYaw,0.).Quaternion(),
		FromShipM(FVector(P.RootX(),P.RootY(),0.)));
	return true;
}


bool ASpaceShip::PoseNavigator(int32 PersonId,USpaceAnimInstance& Anim) const
{
	if (!WyvernNavigator || !WyvernNavigator->Runner.Reserved(PersonId) || !WyvernNavigator->Chair()) { return false; }
	const auto P=WyvernNavigator->Pose();
	if (!P.Rider) { return false; }
	const auto& Q=P.Seat;
	const FTransform& Mounted=WyvernNavigator->Chair()->GetComponentTransform();
	const FVector EyeWorld=ResolveMfdViewerWorldCm();
	// The stock slot is named copilot. Select the chart-reader limb set
	// explicitly so the passenger never reaches for the pilot's controls.
	auto& Bridge=Anim.Bridge;
	Bridge.bMetaHumanPipelineActive=true;
	Bridge.PlanetUpWorld=GetActorUpVector();
	Bridge.DesiredGroundVelLocalCm=FVector2D::ZeroVector;
	Bridge.FacingYawDeltaRad=0.f;
	Bridge.LayerSpec=FSpaceNpcDailySchedule::GetLocomotionLayerSpec(ESpaceLocomotionOverlay::SeatedEngineeringSecondary);
	Bridge.bInSmartObjectSlot=true;
	Bridge.ActiveSlotKind=SpaceNpcSlotIds::SitEngineeringChair();
	Bridge.ContextualAnimAssetPath=TEXT("/Game/Animation/Contextual/CA_Sit_EngineeringStation");
	Bridge.SeatHipTargetWorldCm=Mounted.TransformPosition(FVector(0.,0.,48.));
	Bridge.bHasSeatHipTarget=true;
	Bridge.bHasLookAtTarget=true;
	Bridge.HandIKAlpha=static_cast<float>(Q.Hands);
	Anim.SeatPelvisOffsetZ=10.f;
	Bridge.HeldPropId=NAME_None;
	Bridge.ViewerDistanceCm=static_cast<float>(FVector::Dist(Bridge.SeatHipTargetWorldCm,EyeWorld));

	FSpacePilotFlightInputs Driving;
	Driving.TimeSec=GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.f;
	Driving.Roll=FMath::Clamp(static_cast<float>(-TurnRate.X/1.5),-1.f,1.f);
	Driving.Pitch=FMath::Clamp(static_cast<float>(-TurnRate.Y/1.5),-1.f,1.f);
	FSpaceShipErgonomicSolver Solver;
	auto BodyPose=Solver.EvaluateWorldPose(ESpaceShipStationAnimMode::CopilotMfdOps,Driving,Mounted,0.f);
	BodyPose.bPalmFrames=true;
	const auto Duty=WyvernNavigator->Duty();
	const FVector TabWorldCm=WyvernNavigator->LogTabCm();
	const bool bReaderPose=SpaceDayTrip::UsePassengerPose();
	auto& Clip=Anim.PilotChair;
	Clip.bRising=P.Riser;
	Clip.Sitting=static_cast<float>(Q.Sitting);
	Clip.Seconds=static_cast<float>(Q.ClipSeconds);
	Clip.Weight=static_cast<float>(Q.ClipWeight);
	const double Open=1.-wyvern::chair::Ease(Seat::Deployed,Seat::Stow,P.Panel);
	const double Reading=.5+.31*FMath::Cos(.94*Driving.TimeSec)+.19*FMath::Sin(.451*Driving.TimeSec);
	const FVector Window=Mounted.TransformPosition(FVector(225.,-26.,136.));
	const FVector GlassCentre=WyvernNavigator->Screen()->GetComponentLocation();
	static const bool bPriorManner=FParse::Param(FCommandLine::Get(),TEXT("PriorSeatLife"));
	const auto& Manner=WyvernNavigator->Manner;
	FVector Instrument=FMath::Lerp(Window,GlassCentre,Open*(.54+.42*Reading));
	if (!bPriorManner)
	{
		// The eyes stop on something and jump to the next: a place on the chart, or one outside.
		const FVector Across=Mounted.GetRotation().GetRightVector(), Upward=Mounted.GetRotation().GetUpVector();
		const FVector Chart=GlassCentre+Across*(13.*Manner.U)+Upward*(7.*Manner.V);
		const FVector Out=Window+Across*(95.*Manner.U)+Upward*(42.*Manner.V);
		Instrument=Manner.Look==SpaceSeatedLife::ELook::Pilot ? EyeWorld
			: Manner.Look==SpaceSeatedLife::ELook::Screen ? FMath::Lerp(Out,Chart,Open) : Out;
	}
	const FVector Look=FMath::Lerp(Instrument,TabWorldCm,Duty.Focus);
	Bridge.LookAtWorldCm=FMath::Lerp(Look,EyeWorld,Duty.Meet*(1.-Duty.Focus));
	Bridge.Attention=static_cast<float>(Q.Sitting*(.41+.45*Duty.Meet)*(1.-.83*Duty.Reach));
	BodyPose.HeadLookTarget=Bridge.LookAtWorldCm;
	// A small nod leads the hand down to the log tab. The target for
	// both eyes remains the exact point on the deployed reader.
	BodyPose.HeadTiltOffset.Pitch-=2.8*Duty.Focus;
	if (bReaderPose)
	{
		// Shift the shoulders toward the reader, counter-rotate the neck
		// to keep the existing gaze target and the pilot's eyeline.
		const double Lean=SpaceDayTrip::ReaderPitchDeg*Q.Sitting;
		BodyPose.SpineBreathPitchDeg+=static_cast<float>(Lean);
		BodyPose.HeadTiltOffset.Pitch+=Lean;
	}
	BodyPose.SpineCounterLeanRollDeg-=static_cast<float>(Open*1.86*Driving.Roll);
	BodyPose.SpineBreathPitchDeg+=static_cast<float>(1.18*Duty.Focus+.65*Open*Driving.Pitch);
	if (!bPriorManner)
	{
		// In to the glass or back into the cushion, over on one hip, a deeper breath as they resettle. The head stays up.
		const double Lean=Q.Sitting*(3.4*Manner.Lean-1.3*Manner.Sigh);
		BodyPose.SpineBreathPitchDeg+=static_cast<float>(Lean);
		BodyPose.SpineCounterLeanRollDeg+=static_cast<float>(Q.Sitting*3.6*Manner.Roll);
		BodyPose.HeadTiltOffset.Pitch+=.6*Lean;
		BodyPose.HeadTiltOffset.Roll-=1.9*Q.Sitting*Manner.Roll;
	}

	for (int32 Side=0; Side<2; ++Side)
	{
		const double Sign=Side ? 1. : -1.;
		Clip.Grasp[Side]=0.f;
		auto& Hand=Side ? BodyPose.RightHandTarget : BodyPose.LeftHandTarget;
		const auto Arm=SpaceDayTrip::ReaderArm(Open,Side==1 ? Duty.Reach : 0.);
		const FVector Pad=bReaderPose ? FVector(Arm.Forward,Sign*Arm.Side,Arm.Up) :
			FMath::Lerp(FVector(-5.4,Sign*33.6,74.85),FVector(-2.8,Sign*32.1,74.85),Open);
		const FQuat Flat=Mounted.GetRotation()*FRotationMatrix::MakeFromXY(
			bReaderPose ? FVector(1.,-.18*Sign,-.16) : FVector(1.,-.11*Sign,-.11),FVector::RightVector).ToQuat();
		// (The hand that is not at the keys finds another place along its pad.)
		const double Slid=bPriorManner ? 0. : (Side==0 ? Manner.Slide : 1.-Manner.Slide)*(Side==1 ? 1.-Duty.Reach : 1.);
		Hand.LocationCm=Mounted.TransformPosition(Pad+FVector(4.2*Slid,-Sign*1.3*Slid,0.));
		Hand.Rotation=Flat.Rotator();
		Hand.Weight=static_cast<float>(Q.Hands);
		if (Side==1 && Duty.Reach>0.)
		{
			// The log tab lives in the folding screen's own frame. Use
			// the same anatomical wrist/index solve as the pilot MFDs.
			const auto* Reader=WyvernNavigator->Screen();
			const FVector Shoulder=Mounted.TransformPosition(FVector(10.,19.,111.));
			const FVector Point=((TabWorldCm-Shoulder).GetSafeNormal()*.54-Reader->GetForwardVector()*.46).GetSafeNormal();
			const FQuat Aim=FRotationMatrix::MakeFromXZ(Point,Mounted.GetRotation().GetUpVector()).ToQuat();
			const auto Span=wyvern::helm::ContactFromWristCm(true);
			const FVector Wrist=TabWorldCm-Aim.RotateVector(FVector(Span.x,Span.y,Span.z));
			const double Reach=Duty.Reach;
			const auto Arch=Seat::WristArcCm(Reach);
			Hand.LocationCm=FMath::Lerp(Hand.LocationCm,Wrist,Reach)+
				Mounted.TransformVectorNoScale(bReaderPose ? FVector(Arm.ArchForward,Arm.ArchSide,Arm.ArchUp)
					: FVector(Arch.X,Arch.Y,Arch.Z));
			Hand.Rotation=FQuat::Slerp(Flat,Aim,Reach).Rotator();
			BodyPose.RightMfdReachAlpha=static_cast<float>(Reach);
			Clip.Grasp[1]=static_cast<float>(wyvern::chair::Ease(.54,.96,Reach));
		}
		auto& Foot=Side ? BodyPose.RightFootTarget : BodyPose.LeftFootTarget;
		Foot.LocationCm=Mounted.TransformPosition(FMath::Lerp(
			FVector(34.2,Sign*12.5,17.5),FVector(46.5,Sign*13.,10.5),Open));
		Foot.Weight=static_cast<float>(Q.Tucked);
	}
	Bridge.LeftHandIKWorldCm=BodyPose.LeftHandTarget.LocationCm;
	Bridge.RightHandIKWorldCm=BodyPose.RightHandTarget.LocationCm;
	Anim.SetShipErgonomicPose(BodyPose);
	return true;
}
