#include "SpaceSeatLevel.h"

#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SpaceEyeReading.h"
#include "SpaceOneEye.h"
#include "SpaceShip.h"

namespace
{
	struct FPaints
	{
		TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Near, Far, Fire, Cabin, Still;	// (Still is kept from search to search)
		double SearchS = 0.;
		int32 Told = 0;
	};

	TMap<TWeakObjectPtr<ASpaceShip>, FPaints> Ships;
	constexpr double Noon = 13.3;	// (what SpaceGameMode.cpp gives the eye as its least outside on a clear noon)
	double OutsideEV = Noon, Stops = 0., SeatS = -10., Said = 0.;
	double CabinStops = 0., CabinLift = 0., CabinLiftDue = 0.;
	bool bAboardNow = false;
	uint64 Frame = 0;
	// The Wyvern's airlock, hold and cabin up to the cockpit door, in her metres. (No outside lamp and nothing of the dash lies in it.)
	const FVector CabinFromM(-6.87, -1.95, -.1), CabinToM(4.95, 1.95, 2.55);

	// The cabin's lamps can only go up if their paint knows how. An older download of the assets does not: with its lamps the cabin would be darker by day
	// than before, so all of it stays as it was until the new paint is there. (-AsIfOldLampPaint: for the test of just that.)
	bool KnowsLift()
	{
		float Known = 0.f;
		const auto* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/PBR/M_SpaceGame_Emissive.M_SpaceGame_Emissive"));
		const bool bKnows = Paint && Paint->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("CabinLift")), Known) && !FParse::Param(FCommandLine::Get(), TEXT("AsIfOldLampPaint"));
		if (!bKnows) { UE_LOG(LogTemp, Warning, TEXT("[one eye] M_SpaceGame_Emissive is an older one, the ships' cabins keep their former light. Fetch the assets again (Docs/SETUP.md) or run Tools/unreal/cabin_lift_material.py, then cook.")); }
		return bKnows;
	}

	bool OneEyeOn()
	{
		static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorOneEye")) && !FParse::Param(FCommandLine::Get(), TEXT("PriorSeatLevel")) && KnowsLift();
		return bOn;
	}

	double Given(const TCHAR* Name, float Else)
	{
		FParse::Value(FCommandLine::Get(), Name, Else);
		return Else;
	}

	void Follow()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSeatLevel"));
		if (bPrior || Frame == GFrameCounter) { return; }
		Frame = GFrameCounter;
		static const double SeatRef = Given(TEXT("SeatRef="), -13.1f), CabinRef = Given(TEXT("CabinRef="), -10.f);
		FSpaceEyeReading::Begin();
		const double Eye = FSpaceEyeReading::Stops()-FSpaceEyeReading::Opened, Now = FApp::GetCurrentTime();
		const double Dark = FMath::Max(Noon-OutsideEV, 0.);
		// (Only for who sits there. Whoever stands in the cockpit at night has the eye of the room, and its lamps at the seat's level were three stops too dark for it.)
		const bool bSeatEye = Now-SeatS < .25;
		const double Want = Eye < -25. ? 0. : FMath::Clamp(Eye-(bSeatEye ? SeatRef : CabinRef), 0., Dark);
		// (Slowly, over one to two seconds: a flash, a turn past the sun or the way out of a hangar must not make them pump.)
		const double Dt = FMath::Min(FApp::GetDeltaTime(), .1);
		Stops = FMath::FInterpTo(Stops, Want, Dt, .9);
		CabinStops = OneEyeOn() ? FMath::FInterpTo(CabinStops, Eye < -25. ? 0. : FMath::Clamp(Eye-CabinRef, 0., Dark), Dt, .9) : Stops;
		CabinLift = FMath::FInterpTo(CabinLift, CabinLiftDue, Dt, .9);
		if (FMath::Abs(Said-Stops) > 1.5) { Said = Stops; UE_LOG(LogTemp, Display, TEXT("[seat level] down %.1f stops of %.1f, eye at %.2f"), Stops, Dark, Eye); }
	}

	float WhatIsLeft(const double Down) { return static_cast<float>(FMath::Exp2(-Down-.14*FMath::Max(Down-6., 0.))); }

	int32 StepOf(const ASpaceShip& Ship) { return FSpaceSeatLevel::OneEye(Ship) ? FSpaceSeatLevel::Step() : FMath::RoundToInt(10.*Stops); }

	bool LiesInCabin(const FVector& AtM) { return AtM.X > CabinFromM.X && AtM.Y > CabinFromM.Y && AtM.Z > CabinFromM.Z && AtM.X < CabinToM.X && AtM.Y < CabinToM.Y && AtM.Z < CabinToM.Z; }

	// Tells a paint which part of its piece lies in the cabin, in the piece's own axes; or that all of it does.
	void Lift(const ASpaceShip& Ship, const UStaticMeshComponent& Piece, UMaterialInstanceDynamic& Look, const bool bWhole)
	{
		FBox Box(FVector(-1.e6), FVector(1.e6));
		if (!bWhole)
		{
			Box.Init();
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				Box += Piece.GetComponentTransform().InverseTransformPosition(Ship.FromShipM(FVector(Corner & 1 ? CabinToM.X : CabinFromM.X, Corner & 2 ? CabinToM.Y : CabinFromM.Y, Corner & 4 ? CabinToM.Z : CabinFromM.Z)));
			}
		}
		Look.SetVectorParameterValue(TEXT("CabinFrom"), FLinearColor(FVector3f(Box.Min)));
		Look.SetVectorParameterValue(TEXT("CabinTo"), FLinearColor(FVector3f(Box.Max)));
	}

	// The parameter is one in every light paint (M_SpaceGame_Emissive) and multiplies what the paint's own code has set.
	void Find(ASpaceShip& Ship, FPaints& Paints)
	{
		Paints.Near.Reset(); Paints.Far.Reset(); Paints.Fire.Reset(); Paints.Cabin.Reset(); Paints.Still.RemoveAll([](const auto& Each) { return !Each.IsValid(); });
		const bool bOneEye = FSpaceSeatLevel::OneEye(Ship);
		TInlineComponentArray<UStaticMeshComponent*> Pieces(&Ship);
		for (UStaticMeshComponent* Piece : Pieces)
		{
			for (int32 Slot = 0; Slot < Piece->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Look = Piece->GetMaterial(Slot);
				const UMaterial* Base = Look ? Look->GetBaseMaterial() : nullptr;
				static const FName Light(TEXT("M_SpaceGame_Emissive")), Core(TEXT("M_ShipCore")), Fire(TEXT("M_ShipDrive"));
				if (!Base || (Base->GetFName() != Light && Base->GetFName() != Core && Base->GetFName() != Fire)) { continue; }
				// (Of the paints nobody has taken in hand only the light lines: the others are looked for by their names elsewhere.)
				auto* Own = Cast<UMaterialInstanceDynamic>(Look);
				if (!Own && Look->GetName().EndsWith(TEXT("_Faint"))) { Own = Piece->CreateDynamicMaterialInstance(Slot); }
				if (bOneEye && Base->GetFName() == Light)
				{
					// The small marks and pilot lamps nobody switches burn alike day and night: in the cabin they only go up with the rest by day.
					const bool bWhole = Piece->Bounds.SphereRadius < 350.;
					if (!Own && (!bWhole || LiesInCabin(Ship.ToShipM(Piece->Bounds.Origin))))
					{
						Own = Piece->CreateDynamicMaterialInstance(Slot);
						if (Own) { Lift(Ship, *Piece, *Own, bWhole); Paints.Still.Add(Own); }
					}
					if (Own && Paints.Still.Contains(Own)) { continue; }
				}
				if (!Own) { continue; }
				const FString Name = Own->Parent ? Own->Parent->GetName() : FString();
				if (bOneEye)
				{
					// A piece that lies in the cabin, and the machines there, as a whole. The hull is one piece from nose to nozzles with one paint for
					// all her lines: that paint is told the cabin's box in the piece's own axes and lifts what lies in it.
					const bool bMachine = Name.EndsWith(TEXT("Power")) || Name.EndsWith(TEXT("Coolant")) || Name.EndsWith(TEXT("Shield"));
					if (bMachine || (Piece->Bounds.SphereRadius < 350. && LiesInCabin(Ship.ToShipM(Piece->Bounds.Origin)))) { Paints.Cabin.AddUnique(Own); continue; }
					if (Base->GetFName() == Light && Piece->Bounds.SphereRadius >= 350.)
					{
						Lift(Ship, *Piece, *Own, false);
					}
				}
				(Name.EndsWith(TEXT("Drive")) || Name.EndsWith(TEXT("Burn")) ? Paints.Fire : Name.EndsWith(TEXT("Port")) || Name.EndsWith(TEXT("Stbd")) ? Paints.Far : Paints.Near).AddUnique(Own);
			}
		}
	}
}

void FSpaceSeatLevel::Outside(const double LeastEV) { OutsideEV = LeastEV; }

// (Deep in the night a little further than the eye opens: the panel nearly black, with small lit marks.)
float FSpaceSeatLevel::Share() { Follow(); return WhatIsLeft(Stops); }

bool FSpaceSeatLevel::OneEye(const ASpaceShip& Ship) { return OneEyeOn() && Ship.HasWyvernRefit(); }

double FSpaceSeatLevel::Give()
{
	static const double Further = FMath::Clamp(Given(TEXT("CabinGive="), static_cast<float>(SpaceOneEye::Give)), 0., 3.);
	return Further;
}

void FSpaceSeatLevel::Aboard(const double SeatEV, const double Day, const bool bAboard, const bool bJump)
{
	static const double Look = Given(TEXT("CabinLook="), static_cast<float>(SpaceOneEye::CabinLook));
	CabinLiftDue = OneEyeOn() ? SpaceOneEye::Lift(SeatEV, Day, Look, Give()) : 0.;
	static bool bFirst = true;
	if (bJump || bFirst) { CabinLift = CabinLiftDue; bFirst = false; }
	bAboardNow = OneEyeOn() && bAboard;
}

float FSpaceSeatLevel::ShareInCabin() { Follow(); return WhatIsLeft(CabinStops)*static_cast<float>(FMath::Exp2(CabinLift)); }

void FSpaceSeatLevel::Trace() { UE_LOG(LogTemp, Display, TEXT("[one eye] on=%d aboard=%d cabin lamps up %.2f stops, x %.2f, cockpit x %.2f"), OneEyeOn(), bAboardNow, CabinLift, ShareInCabin(), Share()); }

float FSpaceSeatLevel::ShareAt(const ASpaceShip& Ship, const FVector& AtM) { return OneEye(Ship) && LiesInCabin(AtM) ? ShareInCabin() : Share(); }

float FSpaceSeatLevel::Afar() { Follow(); return static_cast<float>(FMath::Exp2(-.55*Stops)); }

float FSpaceSeatLevel::Fire()
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorJets"));
	if (bPrior) { return Afar(); }
	Follow();
	return static_cast<float>(FMath::Exp2(-1.03*Stops));
}

int32 FSpaceSeatLevel::Step()
{
	Follow();
	const int32 Seat = FMath::RoundToInt(10.*Stops);
	return OneEyeOn() ? FMath::Clamp(Seat, 0, 255) | FMath::Clamp(FMath::RoundToInt(10.*(CabinStops-CabinLift))+60, 0, 255) << 8 : Seat;
}

void FSpaceSeatLevel::Tick(ASpaceShip& Ship, const double Dt, const bool bSeat)
{
	if (bSeat) { SeatS = FApp::GetCurrentTime(); }
	Follow();
	const int32 Now = StepOf(Ship);
	FPaints* Paints = Ships.Find(&Ship);
	if (Now == 0 && (!Paints || Paints->Told == 0)) { return; }
	const APlayerController* Player = Ship.GetWorld()->GetFirstPlayerController();
	FVector Eye = Ship.GetActorLocation();
	FRotator Way;
	if (Player) { Player->GetPlayerViewPoint(Eye, Way); }
	if (FVector::DistSquared(Eye, Ship.GetActorLocation()) > FMath::Square(25000.)) { return; }
	if (!Paints)
	{
		for (auto It = Ships.CreateIterator(); It; ++It) { if (!It.Key().IsValid()) { It.RemoveCurrent(); } }
		Paints = &Ships.Add(&Ship);
	}
	// (Paints may be made anew, by a refit or a burnt part.)
	const bool bSearch = (Paints->SearchS -= Dt) <= 0.;
	if (bSearch) { Paints->SearchS = 3.; Find(Ship, *Paints); }
	if (!bSearch && Paints->Told == Now) { return; }
	static const FName Name(TEXT("SeatLevel")), CabinName(TEXT("CabinLift"));
	if (OneEye(Ship))
	{
		for (const auto& Each : Paints->Near) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(CabinName, ShareInCabin()/Share()); } }
		for (const auto& Each : Paints->Still) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(CabinName, FMath::Exp2(CabinLift)); } }
		for (const auto& Each : Paints->Cabin) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(Name, ShareInCabin()); } }
	}
	for (const auto& Each : Paints->Near) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(Name, Share()); } }
	for (const auto& Each : Paints->Far) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(Name, Afar()); } }
	for (const auto& Each : Paints->Fire) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(Name, Fire()); } }
	if (Paints->Told != Now) { Paints->Told = Now; Ship.ApplyCabinLightState(); }
}
