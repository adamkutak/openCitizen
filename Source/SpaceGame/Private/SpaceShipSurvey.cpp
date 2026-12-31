#include "SpaceShip.h"

#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "SpaceSlopeLanding.h"

void ASpaceShip::TickLandingSurvey(const double Dt)
{
	using spaceflight::field::Needed;
	static const bool bEnabled = !FParse::Param(FCommandLine::Get(),TEXT("NoFieldSurvey"));
	LastSurveyMs = 0.;
	if (bLanded) { SurveyRest += Dt; }
	else { SurveyRest = 0.; }
	const auto Stop = [this]()
	{
		if (Survey.Live) { Survey = {}; }
		SurveyTime = 0.;
	};
	if (!bEnabled || !Pilot || !bWyvernRefit || !Planet || bCruise || bAutoLand || Circuit.IsValid()
		|| Jump != EJump::None || !bPowerPlantOnline || IsWrecked() || bMovingChair || bMapOpen || bTacticalMap
		|| LandingSlotSec > 0. || DepartureSec > 0. || HostileRangeM()<20000. || GroundGapM > 96.)
	{
		Stop();
		return;
	}
	const FVector Centre = GetActorLocation();
	const FVector Up = Planet->UpAt(Centre);
	const FVector Speed = VelocityCm * .01;
	const double Climb = Up.Dot(Speed);
	if (!Needed(GroundGapM,Speed.Size(),Climb,IsGearGoingDown(),false,bLanded,SurveyRest)
		|| Up.Dot(GetActorUpVector()) < .65 || (!Survey.Live && !bLanded && GroundGapM<5. && Climb>0.))
	{
		Stop();
		return;
	}

	// Hand published berths to the approach display. A ship above a
	// station deck may also be many kilometres above the planet below.
	for (const FPad& Pad : Pads)
	{
		if (FVector::DistSquared(Pad.CentreCm,Centre) < FMath::Square(100.*FMath::Max(142.,Pad.SizeM*1.7)))
		{
			Stop();
			return;
		}
	}
	const auto& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const double Height = planet::length(Planet->ToPlanetM(Centre))-Radius;
	if (Height > 25000. || Height < -25000. || (DeckGapM < 96. && AltitudeM() > 225.))
	{
		Stop();
		return;
	}

	const FVector Nose = FVector::VectorPlaneProject(GetActorForwardVector(),Up).GetSafeNormal();
	const FVector Across = Up.Cross(Nose).GetSafeNormal();
	const double SpeedH = FVector::VectorPlaneProject(Speed,Up).Size();
	SurveyTime -= Dt;
	if (!Survey.Live || SurveyTime <= 0.)
	{
		const double Start = FPlatformTime::Seconds();
		FCollisionQueryParams Probe(FName(TEXT("WyvernFieldSurvey")),false,this);
		Probe.AddIgnoredActor(Planet);
		TArray<AActor*> Attached;
		GetAttachedActors(Attached);
		Probe.AddIgnoredActors(Attached);
		const bool bWetWorld = Planet->Visual().bHasWater && !Planet->IsBare();
		static const bool bSlopes = !FParse::Param(FCommandLine::Get(), TEXT("PriorSlopeLanding"));
		Survey = spaceflight::field::Measure([&](double X, double Y)
		{
			const FVector At = Centre + (Nose*X + Across*Y)*100.;
			const planet::Vec3d Dir = planet::normalized(Planet->ToPlanetM(At));
			const auto Ground = Terrain.sampleAt(Dir);
			const bool bWet = bWetWorld && (Ground.underWater() || Ground.heightM<0.);
			const double LevelM = bWet ? FMath::Max(Ground.waterHeightM,0.) : Ground.heightM;
			const FVector Surface = Planet->FromPlanetM(Dir*(Radius+LevelM));
			FHitResult Static;
			// Probe independently of terrain tessellation, then test for a
			// higher collision surface, e.g. a boulder, deck lip or structure.
			if (GetWorld()->LineTraceSingleByObjectType(Static,At+Up*120.,Surface-Up*10.,
				FCollisionObjectQueryParams(ECC_WorldStatic),Probe))
			{
				const double Rise = (Static.ImpactPoint-Surface).Dot(Up)*.01;
				if (Rise > .085)
				{
					return spaceflight::field::Surface{LevelM+Rise,false,true};
				}
			}
			return spaceflight::field::Surface{LevelM,bWet,false};
		}, bSlopes ? spaceflight::slope::MostDeg : 6.35, bSlopes ? spaceflight::slope::MostGrade() : .14);
		SurveyTime = bLanded ? .72 : SpeedH > 4. ? .133 : SpeedH > .65 ? .21 : .33;
		LastSurveyMs = (FPlatformTime::Seconds()-Start)*1000.;
	}
	const FVector Vertical = GetActorQuat().UnrotateVector(Up);
	Survey.Move({Speed.Dot(Nose),Speed.Dot(Across),Climb},
		FMath::Asin(FMath::Clamp(Vertical.X,-1.,1.)), FMath::Atan2(-Vertical.Y,Vertical.Z),IsGearDown(),bLanded);
}
