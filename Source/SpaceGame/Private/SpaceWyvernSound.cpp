#include "SpaceWyvernSound.h"

#include "Audio.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Sound/SoundGroups.h"
#include "Sound/SoundWaveProcedural.h"
#include "SpaceBattle.h"
#include "SpaceCharacter.h"
#include "SpaceGameMode.h"
#include "SpaceShip.h"
#include "SpaceTraffic.h"
#include "SpaceWyvernGlass.h"
#include "SpaceWyvernLift.h"

namespace
{
	TAutoConsoleVariable<float> FlightVolume(TEXT("space.FlightVolume"), .88f,
		TEXT("Wyvern drive, wind, airframe and fly-by gain, 0 to 1.5. 0 fades the flight bus out."));
	TAutoConsoleVariable<float> FlightAlerts(TEXT("space.FlightAlerts"), 1.f,
		TEXT("Cockpit terrain alert volume, 0 to 1. Visual warnings remain active."));

	// Sample actual cabin geometry once on the game thread. The mixer
	// receives direction and gain for three groups of nearby sources.
	void ReadRoom(const ASpaceShip& Ship,spaceflight::sound::Input& State,const FVector& Ear,
		const FVector& Right,bool bInside,bool bPilot)
	{
		using namespace spaceflight::sound;
		static const bool bEnabled = !FParse::Param(FCommandLine::Get(),TEXT("NoWyvernAcoustics"));
		if (!bEnabled || !Ship.HasWyvernRefit() || Ship.IsHidden()) { return; }
		auto& Room = State.Room;
		Room.Fitted=true;
		Room.Riding=bPilot;
		const ASpaceGameMode* Game=Ship.GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		if (Game)
		{
			if (Game->Menu().IsOpen() && !Game->Menu().Page().SpokenLine.IsEmpty()) { Room.Voice=1.f; }
			else if (const auto* Listener=Game->PlayerCharacter(); IsValid(Listener) && Listener->HeardFresh()>0.
				&& Listener->HeardFrom()!=TEXT("TERMINAL") && Listener->HeardFrom()!=TEXT("CARGO"))
			{
				Room.Voice=static_cast<float>(Listener->HeardFresh());
			}
			if (State.Density<.01 && Ship.IsLanded() && State.ListenerM<170. && !Game->StationUpAt(Ear).IsZero())
			{
				State.Density=1.;
			}
		}
		if (!bInside && !bPilot) { return; }
		const FVector ListenerM=Ship.ToShipM(Ear);
		const double EntryX=Ship.Class().DoorM.X;
		const double Along=ListenerM.X-EntryX;
		const double Ramp=Ship.RampState();
		if (bInside)
		{
			// Transition over several normal strides along the deployed
			// ramp. Crossing the cabin test boundary is acoustically soft.
			const double T=FMath::Clamp((Along+1.53)/2.77,0.,1.);
			State.Cabin=1.-Ramp*(1.-T*T*(3.-2.*T));
			State.ListenerM=FVector::Distance(Ship.FromShipM(FVector(-4.3,0.,1.08)),Ear)*.01*(1.-State.Cabin);
		}
		if (State.Cabin<.001) { return; }
		const FVector LocalRight=Ship.GetActorQuat().UnrotateVector(Right);
		const auto Transmission=[&](double X)
		{
			double Pass=1.;
			for (int32 Index=0; Index<Ship.InteriorDoorCount(); ++Index)
			{
				const double Barrier=Ship.InteriorDoorLocalCm(Index).X*.01;
				if ((Barrier-X)*(Barrier-ListenerM.X)>=0.) { continue; }
				const double Depth=FMath::Clamp(FMath::Abs(Barrier-ListenerM.X)/.51,0.,1.);
				Pass*=1.-.84*Depth*(1.-Ship.InteriorDoorOpenAlpha(Index));
			}
			return Pass;
		};
		const auto AddSource=[&](Spot& Bus,const FVector& P,double Emit,double Falloff)
		{
			if (Emit<=.001) { return; }
			const FVector V=P-ListenerM;
			const double Energy=Emit*Transmission(P.X)/(1.+V.SizeSquared()/Falloff);
			const double Pan=LocalRight.Dot(V)/FMath::Sqrt(.32+V.SizeSquared());
			const double Total=Energy+Bus.Gain;
			Bus.Pan=static_cast<float>((Pan*Energy+Bus.Gain*Bus.Pan)/Total);
			Bus.Gain=static_cast<float>(Total);
		};
		Room.Opening=static_cast<float>(Ramp*Transmission(EntryX)/(1.+FMath::Max(0.,Along)*.41));
		Room.Supply=static_cast<float>(Ship.Machinery().Rating(ESpaceBay::LifeSupport));
		AddSource(Room.Intake,FVector(2.485,-1.07,1.77),1.05,4.8);
		AddSource(Room.Intake,FVector(-4.06,.78,1.93),.98,6.3);
		AddSource(Room.Intake,FVector(6.63,-.23,1.91),.77,2.3);
		AddSource(Room.Equipment,FVector(.62,1.05,1.26),1.31,5.4);
		AddSource(Room.Equipment,FVector(-3.91,-.96,1.03),.72,3.4);
		AddSource(Room.Equipment,FVector(7.27,.26,.75),.52,2.6);
		for (int32 Index=0; Index<Ship.InteriorDoorCount(); ++Index)
		{
			const double Open=Ship.InteriorDoorOpenAlpha(Index);
			AddSource(Room.Door,Ship.InteriorDoorLocalCm(Index)*.01,4.*Open*(1.-Open),3.6);
		}
		AddSource(Room.Door,FVector(EntryX,0.,.36),Ramp*(1.-Ramp)*4.4,7.8);
		if (bPilot)
		{
			using spaceflight::profile::Alert;
			const auto& Path=Ship.GroundProfile();
			Room.AlarmVolume=FlightAlerts.GetValueOnGameThread();
			if (Path.Live && Path.Warning==Alert::PullUp) { Room.Warning=Caution::PullUp; }
			else if (Path.Live && Path.Warning==Alert::Terrain && !Ship.FlightCourse()) { Room.Warning=Caution::Low; }
		}
	}

	// The mixer owns the callback and a reference to these plain audio data.
	// The callback never reaches through to the ship, world or other actors.
	struct FDriveStream
	{
		spaceflight::sound::Mailbox Control;
		spaceflight::sound::Synth Voice;
		spaceflight::sound::Mix Last;
		std::array<std::int16_t, 4096> Samples{};
		int32 AgeFrames = 0;

		void Fill(USoundWaveProcedural& Target, int32 Needed)
		{
			if (Control.ReadLatest(Last)) { AgeFrames = 0; }
			if (AgeFrames > spaceflight::sound::SampleRate) { Last = {}; }
			while (Needed > 1)
			{
				const int32 Frames = FMath::Min(Needed, static_cast<int32>(Samples.size())) / 2;
				Voice.Render(Last, Samples.data(), Frames);
				Target.QueueAudio(reinterpret_cast<const uint8*>(Samples.data()), Frames * 4);
				Needed -= Frames*2;
				AgeFrames = FMath::Min(AgeFrames + Frames, spaceflight::sound::SampleRate*2);
			}
		}
	};
}

// A single stereo source covers the two engine cores, canopy, airflow and up
// to two nearby moving ships. Contacts compete by audible gain and retain
// their voice through a crossing. No per-enemy components or audio ticks.
struct FSpaceWyvernSound
{
	TSharedPtr<FDriveStream, ESPMode::ThreadSafe> Stream;
	TWeakObjectPtr<UAudioComponent> Speaker;
	TArray<TWeakObjectPtr<AActor>> Nearby;
	TWeakObjectPtr<AActor> Selected[spaceflight::sound::Voices];
	double SurveyIn = 0.;
	double Quiet = 0.;
	double RetryIn = 0.;
	float Volume = 0.f;

	void Stop()
	{
		if (UAudioComponent* Playing = Speaker.Get()) { Playing->FadeOut(.15f, 0.f); }
		Speaker.Reset();
		Stream.Reset();
	}

	void FindTraffic(UWorld* World, const double Dt, const FVector& Ear, const FVector& Right,
		const FVector& Velocity, const spaceflight::sound::Input& Input, spaceflight::sound::Mix& Mix)
	{
		using namespace spaceflight::sound;
		SurveyIn -= Dt;
		if (SurveyIn <= 0.)
		{
			Nearby.Reset();
			const auto Consider = [this, &Ear](AActor* Other)
			{
				if (Other && !Other->IsHidden() && FVector::DistSquared(Ear, Other->GetActorLocation()) < 180000.*180000.)
				{
					Nearby.Add(Other);
				}
			};
			for (TActorIterator<ASpaceRaider> It(World); It; ++It) { Consider(*It); }
			for (TActorIterator<ASpaceVisitor> It(World); It; ++It) { Consider(*It); }
			SurveyIn = .19;
		}
		struct FContact
		{
			AActor* Actor = nullptr;
			FlyBy Pass;
			float Weight = 0.f;
			int32 Previous = INDEX_NONE;
		};
		FContact Best[Voices];
		for (const auto& Link : Nearby)
		{
			AActor* Other = Link.Get();
			if (!Other || Other->IsHidden()) { continue; }
			FVector OtherVelocity;
			if (const ASpaceRaider* Craft = Cast<ASpaceRaider>(Other))
			{
				if (!Craft->IsAlive()) { continue; }
				OtherVelocity = Craft->Velocity();
			}
			else if (const ASpaceVisitor* Guest = Cast<ASpaceVisitor>(Other))
			{
				if (Guest->IsDown() || Guest->IsGone()) { continue; }
				OtherVelocity = Guest->VelocityCmPerSec();
			}
			else { continue; }
			const FVector Offset = Other->GetActorLocation() - Ear;
			const double D = Offset.Size();
			if (D < 1. || D > 62000.) { continue; }
			const FVector Bearing = Offset/D;
			const FlyBy Candidate = Passing(D*.01, FVector::DotProduct(Velocity-OtherVelocity,Bearing)*.01,
				OtherVelocity.Size()*.01, FVector::DotProduct(Bearing, Right), Input.Density, Input.Cabin);
			if (Candidate.Gain < .001f) { continue; }
			FContact Voice{Other, Candidate, Candidate.Gain};
			for (int32 i = 0; i < Voices; ++i)
			{
				if (Selected[i].Get() == Other)
				{
					Voice.Previous = i;
					Voice.Weight *= 1.24f;
					break;
				}
			}
			for (FContact& Winner : Best)
			{
				if (Voice.Weight > Winner.Weight) { Swap(Voice, Winner); }
			}
		}
		// Rank before assigning oscillators. An existing contact that comes
		// last in the actor list must not evict a second audible ship.
		for (auto& Slot : Selected) { Slot.Reset(); }
		for (const FContact& Winner : Best)
		{
			if (Winner.Previous == INDEX_NONE) { continue; }
			Selected[Winner.Previous] = Winner.Actor;
			Mix.Nearby[Winner.Previous] = Winner.Pass;
		}
		for (const FContact& Winner : Best)
		{
			if (Winner.Previous != INDEX_NONE || !Winner.Actor) { continue; }
			for (int32 i = 0; i < Voices; ++i)
			{
				if (Selected[i].IsValid()) { continue; }
				Selected[i] = Winner.Actor;
				Mix.Nearby[i] = Winner.Pass;
				break;
			}
		}
	}

	spaceflight::sound::Mix Sample(ASpaceShip& Ship, APlayerController& Player, const double Dt)
	{
		const bool bPilot = Ship.HasPilot() && Player.GetViewTarget() == &Ship;
		const APlayerCameraManager* Camera = Player.PlayerCameraManager;
		const FVector Riding = Ship.RidingLens(Camera->GetCameraLocation());
		const bool bInside = !bPilot && Ship.IsInCabin(Riding);
		const FVector Ear = bPilot ? Ship.FromShipM(Ship.CockpitEyeLocalM()) : bInside ? Riding : Camera->GetCameraLocation();
		const FVector Right = Camera->GetCameraRotation().Quaternion().GetRightVector();
		const FVector DriveCm = Ship.FromShipM(FVector(-4.3,0.,1.08));
		const APawn* Pawn = Player.GetPawn();
		const FVector Velocity = bPilot || bInside ? Ship.Velocity() : Pawn ? Pawn->GetVelocity() : FVector::ZeroVector;
		const auto& State = Ship.Handling();
		const auto& Wind = State.WindMps;
		const FVector Flow = Ship.GetActorQuat().UnrotateVector(Ship.Velocity()*.01) - FVector(Wind.x, Wind.y, Wind.z);
		const bool bAlive = !Ship.IsWrecked() && !Ship.IsHidden();
		spaceflight::sound::Input Input;
		Input.Power = bAlive && Ship.IsPowerPlantOnline() ? Ship.PowerBootProgress() : 0.;
		Input.Spool = bAlive && Ship.IsEnginesOnline() ? Ship.EngineSpoolProgress() : 0.;
		Input.Flying = !Ship.IsLanded();
		Input.Load = Ship.Thrust();
		Input.Boost = State.Boost;
		Input.FlowMps = Flow.Size();
		Input.Sheath = Ship.LeadingEdge().Sheath;
		if (Ship.HasWyvernRefit())
		{
			const auto& Loop = Ship.CoolingLoop();
			Input.Crossing = Loop.Pulse;
			Input.Exchanger = Loop.Pump*1.57+.251*Loop.Coil;
			Input.Servos = Loop.Actuation;
			Input.Expansion = Loop.Vacuum;
		}
		Input.Slip = State.SlipRad;
		Input.Incidence = State.IncidenceRad;
		Input.Density = Ship.IsCruising() || Ship.WarpAmount() > 0. ? 0. : State.Density;
		Input.Turbulence = State.Turbulence;
		Input.Braking = State.Braking;
		Input.Gear = Ship.GearState();
		Input.StrokeM = Ship.GearStrokeM();
		Input.Venting = Ship.IsVentingHeat();
		Input.Warp = Ship.WarpAmount();
		Input.ListenerM = bPilot || bInside ? 0. : FVector::Dist(DriveCm,Ear)*.01;
		Input.CameraPan = FVector::DotProduct((DriveCm-Ear).GetSafeNormal(),Right);
		Input.Cabin = bPilot ? 1.-Ship.ShipViewBlendAlpha() : bInside ? 1. : 0.;
		ReadRoom(Ship,Input,Ear,Right,bInside,bPilot);
		Input.SeatMotor = Ship.PilotChairMoving() ? Ship.PilotChairPose().Drive : 0.;
		if (const auto* Lift = Ship.LiftEquipment())
		{
			static_assert(spaceflight::sound::LiftCount == spaceflight::lift::Wells);
			Input.Shutters = Lift->Aperture();
			Input.Wash = Lift->Wash();
			for (int32 I=0; I<spaceflight::lift::Wells; ++I) { Input.Lift[I] = Lift->Thrust(I); }
		}
		if (const auto* Glass = Ship.GlassEquipment(); Glass && Input.Cabin>0.)
		{
			const double Reach = bPilot ? 1. : FMath::Clamp(.34+.098*Ship.ToShipM(Ear).X,.13,1.);
			Input.Rain = Glass->Pane.Impact*Reach;
			Input.Demist = Glass->Pane.Heater ? (1.-.76*Glass->Pane.Heat)*Reach : 0.;
		}
		auto Mix = spaceflight::sound::Resolve(Input);
		FindTraffic(Ship.GetWorld(),Dt,Ear,Right,Velocity,Input,Mix);
		if (Ship.IsHidden()) { Mix.Gain = 0.f; }
		return Mix;
	}

	void Tick(ASpaceShip& Ship, APlayerController& Player, const float Level, const double Dt)
	{
		const auto Mix = Sample(Ship, Player, Dt);
		const bool bMachine = Mix.Power + Mix.Drive + Mix.Pressure + Mix.Vent + Mix.Warp + Mix.Rain + Mix.Demist
			+ Mix.SeatMotor + Mix.Door.Gain > .001f;
		bool bLoud = bMachine && Mix.Gain > .001f;
		for (const auto& NearbyMix : Mix.Nearby) { bLoud |= NearbyMix.Gain > .001f; }
		Quiet = bLoud ? 0. : Quiet+Dt;
		RetryIn -= Dt;
		if (Quiet > 1.45)
		{
			if (Stream.IsValid()) { Stop(); }
			return;
		}
		if (!Speaker.IsValid() || !Speaker->IsPlaying())
		{
			if (!bLoud || RetryIn > 0.) { return; }
			RetryIn = 2.;
			Stream = MakeShared<FDriveStream, ESPMode::ThreadSafe>();
			Stream->Control.Publish(Mix);
			auto* Wave = NewObject<USoundWaveProcedural>(GetTransientPackage());
			Wave->SetSampleRate(spaceflight::sound::SampleRate);
			Wave->NumChannels = 2;
			Wave->Duration = INDEFINITELY_LOOPING_DURATION;
			Wave->bLooping = false;
			Wave->SoundGroup = SOUNDGROUP_Effects;
			Wave->Priority = 1.5f;
			Wave->OnSoundWaveProceduralUnderflow.BindLambda([Source = Stream](USoundWaveProcedural* Consumer, int32 Requested)
			{
				if (Consumer) { Source->Fill(*Consumer, Requested); }
			});
			Volume = Level;
			Speaker = UGameplayStatics::SpawnSoundAttached(Wave, Ship.GetRootComponent(), NAME_None, FVector::ZeroVector,
				FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true, Volume);
			return;
		}
		if (Volume != Level)
		{
			Volume = Level;
			Speaker->SetVolumeMultiplier(Level);
		}
		Stream->Control.Publish(Mix);
	}
};

void FSpaceWyvernRecorder::Observe(ASpaceShip& Ship, APlayerController& Player, const double Dt)
{
	if (!Player.PlayerCameraManager || Dt <= 0. || Elapsed >= 180.) { return; }
	if (!Probe.IsValid()) { Probe = MakeShared<FSpaceWyvernSound>(); }
	Elapsed += FMath::Min(Dt, .25);
	const int32 End = FMath::RoundToInt32(Elapsed*spaceflight::sound::SampleRate);
	if (End > TotalFrames)
	{
		Points.Add(FPoint{Probe->Sample(Ship, Player, Dt), End-TotalFrames});
		TotalFrames = End;
	}
}

bool FSpaceWyvernRecorder::WriteWave(const FString& Path) const
{
	if (TotalFrames < spaceflight::sound::SampleRate) { return false; }
	TArray<int16> Audio;
	Audio.SetNumUninitialized(TotalFrames * 2);
	int32 Frame = 0;
	spaceflight::sound::Synth Source;
	for (const FPoint& Point : Points)
	{
		Source.Render(Point.Targets, Audio.GetData() + 2*Frame, Point.Frames);
		Frame += Point.Frames;
	}
	TArray<uint8> Wave;
	SerializeWaveFile(Wave, reinterpret_cast<const uint8*>(Audio.GetData()), TotalFrames*4, 2, spaceflight::sound::SampleRate);
	return FFileHelper::SaveArrayToFile(Wave, *Path);
}

void ASpaceShip::StopWyvernSound()
{
	if (WyvernSound.IsValid())
	{
		WyvernSound->Stop();
		WyvernSound.Reset();
	}
}

void ASpaceShip::TickWyvernSound(const double Dt)
{
	static const bool bDisabled = FParse::Param(FCommandLine::Get(), TEXT("NoFlightAudio"));
	UWorld* World = GetWorld();
	const float Level = FMath::Clamp(FlightVolume.GetValueOnGameThread(), 0.f, 1.5f);
	if (Dt <= 0.) { return; }
	if (bDisabled || bShell || Level <= 0.f || !World || !FApp::CanEverRenderAudio() || !World->AllowAudioPlayback()
		|| IsRunningCommandlet() || GIsAutomationTesting)
	{
		StopWyvernSound();
		return;
	}
	const ASpaceGameMode* Game = World->GetAuthGameMode<ASpaceGameMode>();
	APlayerController* Local = World->GetFirstPlayerController();
	if (!Game || Game->PlayerShip() != this || !Local || !Local->PlayerCameraManager)
	{
		StopWyvernSound();
		return;
	}
	if (!WyvernSound.IsValid()) { WyvernSound = MakeShared<FSpaceWyvernSound>(); }
	WyvernSound->Tick(*this, *Local, Level, Dt);
}
