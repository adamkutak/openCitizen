// -RaiderAirTest, -RaiderPadTest, -RaiderHelmTest, -RaiderCabinTest,
// -RaiderDeckTest, -RaiderFitterTest, -RaiderGlassTest, -RaiderTouchdownTest,
// -RaiderSeatTest, -RaiderTerrainTest, -RaiderCourierTest, -RaiderEntryTest,
// -RaiderTransitTest, -RaiderFieldTest, -RaiderPortraitTest or -RaiderCourseTest
// [-RaiderAirDir=/absolute/path] [-RecordFlightAudio] on a rendered build.
// -RaiderHelmTest -CheckFaceplate records the indexed controls before a normal launch.
// -RaiderSeatTest -CheckTransfer records the pilot seat, both hands and rudder boards.
// -RaiderAirTest -CheckOrbitalDescent starts at 150 km. Add -FlightTimingOnly to omit stills.
// -RaiderAirTest -CheckMeadow follows the ordinary seated view on a continuous descent.
// -RaiderAirTest -CheckYaw flies the Wyvern through four level turns.
// -RaiderGlassTest -CheckShade uses the actual glove controls and sunlight.
// -RaiderPortraitTest -CheckDrive compares two pilot-selected cooling modes.
// Uses real actors, the ordinary player helm, escort orders and a lander's
// complete arrival / unloading / departure. Scripted inputs and shots
// observe normal game ticks, including the AI, steering and weather.
#include "SpaceGameMode.h"
#include "SpaceReview.h"
#include "SpaceTextureReview.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SpaceAnimInstance.h"
#include "SpaceBattle.h"
#include "SpaceCharacter.h"
#include "SpaceCourierRack.h"
#include "SpaceCourierTransfer.h"
#include "SpaceCourseProjector.h"
#include "SpaceMeadowApproach.h"
#include "SpaceOrbitalApproach.h"
#include "SpaceProps.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceShip.h"
#include "SpaceShipCourse.h"
#include "SpaceShipReturn.h"
#include "SpaceSite.h"
#include "SpaceWyvernAero.h"
#include "SpaceWyvernCabin.h"
#include "SpaceWyvernFitter.h"
#include "SpaceWyvernEntry.h"
#include "SpaceWyvernGlass.h"
#include "SpaceWyvernFinish.h"
#include "SpaceWyvernHelm.h"
#include "SpaceWyvernAttitude.h"
#include "SpaceWyvernLift.h"
#include "SpaceWyvernLanding.h"
#include "SpaceWyvernNavigator.h"
#include "SpaceWyvernSound.h"
#include "SpaceWyvernTransferRig.h"
#include "SpaceWyvernView.h"
#include "SpaceTransitPilot.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogRaiderAir, Display, All);

struct FRaiderAirRun
{
	enum class EPass : uint8 { Delivery, JoinAir, JoinOrbit, Recovery, Pad, Helm, Course, Cabin, Deck, Fitter, Glass, Touchdown, Seat, Terrain, Courier, Entry, Transit, Field, Portrait, Yaw, Meadow, Finish };
	EPass Pass = EPass::Delivery;
	TSharedPtr<struct FSpaceMeadowFilm> Meadow;
	bool bOrbitalApproach = false;
	bool bYawOnly = false;
	struct FYawTrial
	{
		FVector Course = FVector::ForwardVector;
		double StartPitchDeg = 0.;
		double StartHeightM = 0.;
		double PeakBankDeg = 0.;
		double PeakPitchDeg = 0.;
		double PeakRiseM = 0.;
		double MinSpeedMps = 1.e8;
		double MinGapM = 1.e8;
		double StartSec = -1.;
		double LeanSec = -1.;
		double ReleasedSec = -1.;
		double LevelSec = -1.;
		bool bLeaning = false;
		bool bMouse = false;
	} Turn;
	bool bPadOnly = false;
	bool bHelmOnly = false;
	bool bCheckMouseStick = false;
	bool bCheckFaceplate = false;
	struct FPlateCheck
	{
		bool bReference=false;
		FVector2D BreakerUV{-1.,-1.};
		double SetAt=-1.,PressAt=-1.,ContactAt=-1.;
		double DialDegrees=0.,LastReading=0.,FirstContact=-1.;
		double Twist=0.,Closest=1.e4,Furthest=0.,NearGlass=1.e4,HeatTime=-1.;
		int32 Drove=0, Approaches=0, Replies=0;
		bool bRaised=false,bImmediate=false,bBrokeFocus=false,bStood=false;
	} Plate;
	bool bCheckHover = false;
	bool bCheckWash = false;
	bool bBadWash = false;
	int32 WashSamples = 0;
	double PeakBell = 0.;
	double MaxFootprintError = 0.;
	bool bCheckFinish = false;
	bool bCheckShade = false;
	FVector2D ShadeStart = FVector2D::ZeroVector;
	struct FWindowPress
	{
		int32 Key = INDEX_NONE;
		double Time = -1.;
		double ErrorCm = 1.e8;
		double TravelMm = 0.;
		double RollDeg = 0.;
		int32 PreviousState = INDEX_NONE;
		bool bLatched = false;
		// Clip time comes from the phase clock. The independently
		// sampled arm clock can differ by one tick after input.
		double ClickSec = -1.;
		double PeakTravelMm = 0.;
		int32 Samples = 0;
		TSharedPtr<FJsonObject> Timeline;
	} Window;
	bool bCheckAero = false;
	bool bCheckDrive = false;
	struct FPressureCheck
	{
		struct FBurn
		{
			double Started = -1., Released = -1., CoastS = 0.;
			double Before = 0., After = 0., Gain = 0., Rate = 0.;
			double Limit = 0., Boost = 0., Speed = 0., Reach = 0.;
			double Gear = 0., Density = 0., Initial = 0.;
			bool bMeasured = false;
		} Trial[2];
		double ErrorCm = 0., Thermal = 0., FramePeakMs = 0.;
		double Airspeed = 0., PeakPulse = 0., Intake = 0., Spread = 0.;
		double Cone = 0., Wing = 0., Retained = 0., HotPad = 0.;
		double TapSec = -1., SwitchedSec = -1., ClosestCm = 1.e6;
		int32 VeilFrames = 0, Sequence = 0, Parked = -1, ParkedRotors = -1;
		double MaxEdge = 0., ForwardM = 0., BeamM = 0.;
		int32 UnsafeViews = 0, InteriorViews = 0, ExteriorViews = 0, ViewChanges = 0;
		bool bOutside = false;
		bool bNoRig = false, bNoVeil = false, bNoFlame = false;
	} Drive;
	bool bVaneAligned = true;
	double MaxVane = 0.;
	double MaxStarboardBias = 0.;
	double MaxPortBias = 0.;
	double MaxSpill = 0.;
	float PocketLumens = 0.f;
	int32 CameraCuts = 0;
	int32 DetailShot = 0;
	bool bScriptedCut = false;
	bool bHeaterOn = false;
	bool bSawFineSlew = false;
	double WidestStepM = 0.;
	double HoverArrival = -1.;
	FVector HoverMarkCm = FVector::ZeroVector;
	bool bCourseOnly = false;
	bool bHighCourse = false;
	bool bCheckReplay = false;
	bool bExpectProjection = false;
	bool bAllAligned = true;
	bool bReferenceMoved = false;
	bool bReplayEase = false;
	bool bReplayBrake = false;
	int32 BestFrames = 0;
	int32 AheadFrames = 0;
	bool bCabinOnly = false;
	bool bCheckHab = false;
	double PeakCabinHeightM = 0.;
	FString CabinFloor;
	bool bDeckOnly = false;
	bool bFitterOnly = false;
	bool bGlassOnly = false;
	bool bTouchdownOnly = false;
	bool bSeatOnly = false;
	bool bCheckNavigator = false;
	bool bCheckTransfer = false;
	struct FTransferCheck
	{
		int32 GripFrames[2] = {};
		int32 VisibleFrames[2] = {};
		int32 HeelFrames = 0;
		int32 Clicks = 0;
		int32 CancelStep = 0;
		double SignedDepthCm[2] = {};
		double DepthPeakCm[2] = {};
		double AcrossPeakCm[2] = {};
		double PadPeakCm = 0.;
		double AnkleCm = 0.;
		double BallCm = 0.;
		double ThumbsCm = 0.;
		double TimedSec = -1.;
		double ClickDelayS = 0.;
		double PalmPeakMps = 0.;
		double LastSampleS = 0.;
		double MinTipCm[2] = {999.,999.};
		double LeftTravel = 0.;
		double RightTravel = 0.;
		double MaxRoll = 0.;
		double MaxPitch = 0.;
		double Down = 0.;
		double LiftHeightM = 0.;
		FVector LastWristCm[2] = {};
		bool bCancelStarted = false;
		bool bQueued = false;
		bool bStayedWhite = false;
		bool bSawRed = false;
		bool bSawDark = false;
		bool bSawWhite = false;
	} Transfer;
	int32 NavTicket = INDEX_NONE;
	int32 NavChecks = 0;
	bool bNavAligned = true;
	bool bSawNavTouch = false;
	bool bSawNavWithdrawal = false;
	bool bSawNavReply = false;
	bool bNavCalled = false;
	bool bTerrainOnly = false;
	bool bCourierOnly = false;
	bool bEntryOnly = false;
	bool bTransitOnly = false;
	bool bCheckReturn = false;
	int32 GuidanceFrames = 0;
	double ReturnMs = 0.;
	double PeakReturnMs = 0.;
	bool bFieldOnly = false;
	bool bPortraitOnly = false;
	FVector RidgeOffsetCm = FVector::ZeroVector;
	double WorstShoeCm = 0.;
	double LastToeCm = 0.;
	bool bSteep = false;
	bool bLevel = false;
	bool bClearedRidge = false;
	double RidgeProbeSec = 0.;
	double RidgeReadySec = -1.;
	int32 FieldLogs = 0;
	spaceflight::transit::Flight Trip;
	double VacuumSec = 0.;
	double DepartSheath = 0.;
	double HomeSheath = 0.;
	double WorstStep = 0.;
	double PreviousDt = 0.;
	double WorstGlobeDeg = 0.;
	double WorstBallCm = 0.;
	bool bHeatWindow = false;
	bool bGreenGear = false;
	bool bDarkGear = false;
	bool bMovingGear = false;
	FVector PrevHere = FVector::ZeroVector;
	FVector PrevVelocity = FVector::ZeroVector;
	double PeakSheath = 0.;
	double PeakSkin = 0.;
	double PeakPressureKPa = 0.;
	double PeakBuffet = 0.;
	double EntryTime = 0.;
	TWeakObjectPtr<ASpaceCrate> Portable;
	double MaxJointCm = 0.;
	double MaxDrawerCm = 0.;
	double MaxEyeCm = 0.;
	double GripTotalCm = 0.;
	double StartingKg = 0.;
	double WorstTiltDeg = 0.;
	bool bSawGrip = false;
	bool bSawBend = false;
	bool bSawSocket = false;
	int32 GripReadings = 0;
	double PickupErrorCm = 0.;
	double ReturnErrorCm = 0.;
	int32 PickupFrames = 0;
	int32 ReturnFrames = 0;
	double TraceMs = 0.;
	double PeakTraceMs = 0.;
	double TraceDuration = 0.;
	int32 TraceCount = 0;
	int32 TraceFrames = 0;
	double PalmRestErrorCm = 1.e8;
	double MaxChairErrorCm = 0.;
	double MaxFootSweepCm = 0.;
	double MaxEyeStepCm = 0.;
	double MaxEyeStepDeg = 0.;
	double MaxFovStepDeg = 0.;
	double LastSeatFovDeg = 0.;
	bool bBackKitAtStart = false;
	bool bSawSeatProp = false;
	FTransform LastChairEye;
	bool bTrackingEye = false;
	bool bSawSitClip = false;
	bool bSawRiseClip = false;
	TWeakObjectPtr<ASpaceNpc> Mechanic;
	double StrongestWash = 0.;
	double StrongestTrail = 0.;
	int32 PeakGroundPuffs = 0;
	int32 PeakTrailPuffs = 0;
	TUniquePtr<FSpaceWyvernRecorder> Take;
	bool bStoresSaved = false;
	FSpaceInventory SavedPack;
	FSpaceInventory SavedHold;
	double ClickedSec = -1.;
	FVector2D Aim = FVector2D::ZeroVector;
	double MinTipErrorCm = 1.e8;
	TWeakObjectPtr<ASpaceRaider> Subject;
	FVector FieldCm = FVector::ZeroVector;
	FVector Ahead = FVector::ForwardVector;
	FVector Across = FVector::RightVector;
	FVector Vertical = FVector::UpVector;
	double Timer = 0.;
	double NextSample = 0.;
	double BankDeg = 0.;
	double AirBankDeg = 0.;
	double LowestM = 1.e8;
	double HighestStrokeM = 0.;
	double StationErrorM = 1.e8;
	double PeakStationErrorM = 0.;
	double ClosestWingM = 1.e8;
	double FastestLeaderMps = 0.;
	bool bClimbing = false;
	bool bUnloaded = false;
	bool bGearDown = false;
	bool bDoorSafe = true;
	bool bWaiting = false;
	int32 Errors = 0;
	FString Directory;
	TSet<FString> Images;
	TArray<TSharedPtr<FJsonValue>> Checks;
	TArray<TSharedPtr<FJsonValue>> Samples;
	TArray<TSharedPtr<FJsonValue>> ContactTimeline;

	const TCHAR* Label() const
	{
		switch (Pass)
		{
		case EPass::Delivery: return TEXT("delivery");
		case EPass::JoinAir: return TEXT("join_air");
		case EPass::JoinOrbit: return TEXT("join_orbit");
		case EPass::Recovery: return TEXT("recovery");
		case EPass::Pad: return TEXT("pad");
		case EPass::Helm: return TEXT("helm");
		case EPass::Course: return TEXT("course");
		case EPass::Cabin: return TEXT("cabin");
		case EPass::Deck: return TEXT("deck");
		case EPass::Fitter: return TEXT("fitter");
		case EPass::Glass: return TEXT("glass");
		case EPass::Touchdown: return TEXT("touchdown");
		case EPass::Seat: return TEXT("seat");
		case EPass::Terrain: return TEXT("terrain");
		case EPass::Courier: return TEXT("courier");
		case EPass::Entry: return TEXT("entry");
		case EPass::Transit: return TEXT("transit");
		case EPass::Field: return TEXT("field");
		case EPass::Portrait: return TEXT("portrait");
		case EPass::Meadow: return bOrbitalApproach ? TEXT("orbital") : TEXT("meadow");
		case EPass::Yaw: return TEXT("yaw");
		default: return TEXT("complete");
		}
	}

	void Check(const bool bOk, const FString& Note)
	{
		UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] %s %s %s"), Label(), bOk ? TEXT("ok") : TEXT("FAILED"), *Note);
		Errors += bOk ? 0 : 1;
		auto Record = MakeShared<FJsonObject>();
		Record->SetStringField(TEXT("pass"), Label());
		Record->SetStringField(TEXT("check"), Note);
		Record->SetBoolField(TEXT("ok"), bOk);
		Checks.Add(MakeShared<FJsonValueObject>(Record));
	}

	bool Save(const bool bComplete) const
	{
		auto Report = MakeShared<FJsonObject>();
		Report->SetBoolField(TEXT("complete"), bComplete);
		Report->SetBoolField(TEXT("ok"), bComplete && Errors == 0);
		Report->SetNumberField(TEXT("failure_count"), Errors);
		Report->SetNumberField(TEXT("screenshots"), Images.Num());
		Report->SetNumberField(TEXT("camera_cuts"), CameraCuts);
		Report->SetArrayField(TEXT("checks"), Checks);
		Report->SetArrayField(TEXT("samples"), Samples);
		if (bCheckShade) { Report->SetArrayField(TEXT("contact_timeline"), ContactTimeline); }
		FString Data;
		const auto Writer = TJsonWriterFactory<>::Create(&Data);
		const TCHAR* Name = bOrbitalApproach ? TEXT("raider_orbital.json") : Meadow ? TEXT("raider_meadow.json") : bYawOnly ? TEXT("raider_yaw.json") : bCheckDrive ? TEXT("raider_drive.json") : bPortraitOnly ? TEXT("raider_portrait.json") :
			bFieldOnly ? TEXT("raider_field.json") : bTransitOnly ? TEXT("raider_transit.json") :
			bEntryOnly ? TEXT("raider_entry.json") : bCourierOnly ? TEXT("raider_courier.json") :
			bTerrainOnly ? TEXT("raider_terrain.json") : bSeatOnly ? TEXT("raider_seat.json") : bTouchdownOnly ? TEXT("raider_touchdown.json")
			: bGlassOnly ? TEXT("raider_glass.json") : bFitterOnly ? TEXT("raider_fitter.json")
			: bDeckOnly ? TEXT("raider_deck.json") : bCabinOnly ? TEXT("raider_cabin.json")
			: bCourseOnly ? TEXT("raider_course.json") : bHelmOnly ? TEXT("raider_helm.json")
			: bPadOnly ? TEXT("raider_pad.json") : TEXT("raider_air.json");
		return FJsonSerializer::Serialize(Report, Writer) && FFileHelper::SaveStringToFile(Data,
			*(Directory / Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	void Exit()
	{
		SpaceReview::Finish();
		if (Take)
		{
			Check(Take->WriteWave(Directory / TEXT("flight.wav")), TEXT("48 kHz stereo drive recording"));
		}
		if (!Save(true))
		{
			UE_LOG(LogRaiderAir, Error, TEXT("[raider-air] Cannot write telemetry to %s"), *Directory);
			++Errors;
		}
		UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] done, %d checks, %d failures, %d images in %s"),
			Checks.Num(), Errors, Images.Num(), *Directory);
		FPlatformMisc::RequestExitWithStatus(false, Errors == 0 ? 0 : 1);
	}

	FVector At(const double X, const double Y, const double Z) const
	{
		return FieldCm + (Ahead * X + Across * Y + Vertical * Z) * 100.;
	}

	void BeginPass(ASpaceRaider& Craft)
	{
		Subject = &Craft;
		Craft.SetActorTickEnabled(false);
		bWaiting = true;
		Timer = NextSample = BankDeg = FastestLeaderMps = 0.;
		LowestM = StationErrorM = ClosestWingM = 1.e8;
		PeakStationErrorM = 0.;
		const FSpaceShipExterior& Rig = Craft.Exterior;
		const FString HullName = GetNameSafe(Craft.Body->GetStaticMesh());
		const bool bCargo = Pass == EPass::Delivery;
		const FString Wanted = bCargo ? TEXT("wyvern_v7") : TEXT("shrike_v7");
		bool bGlass = false;
		for (const TWeakObjectPtr<UStaticMeshComponent>& Layer : Rig.Layers)
		{
			bGlass |= Layer.IsValid() && GetNameSafe(Layer->GetStaticMesh()).Contains(TEXT("_glass"));
		}
		Check(HullName.Contains(Wanted) && bGlass && Rig.HasMovingParts(), FString::Printf(
			TEXT("%s + %d layers, glass %d"), *HullName, Rig.Layers.Num(), bGlass));
	}

	// Read the pose which was actually committed to the runtime components,
	// independently of the nominal trajectory the landing controller wanted.
	double Time() const { return Subject->Life; }

	void Record(const ASpaceShip& Leader, const APlanetActor& Body, const double Dt, const TCHAR* Picture = nullptr)
	{
		const ASpaceRaider& Craft = *Subject.Get();
		const FSpaceShipExterior& Rig = Craft.Exterior;
		const double T = Time();
		const double Bank = FMath::RadiansToDegrees(Craft.BankRad());
		BankDeg = FMath::Max(BankDeg, FMath::Abs(Bank));
		FastestLeaderMps = FMath::Max(FastestLeaderMps, Leader.SpeedMps());
		HighestStrokeM = FMath::Max(HighestStrokeM, Rig.LastStrokeM);
		bClimbing |= Craft.FlightStick.Climb > .46;
		if (Pass == EPass::Delivery)
		{
			bGearDown |= Craft.LandedFor >= 0. && Rig.LastGear > .99;
			bUnloaded |= Rig.LastRamp > .99;
			bDoorSafe &= Rig.LastRamp < .001 || (Rig.LastGear > .99 && Craft.LandedFor > 0. && Craft.Velocity().Size() < 12.);
		}
		const double GapM = FVector::Dist(Craft.GetActorLocation(), Leader.FromShipM(FVector(-65., 70., 12.))) * .01;
		if (T >= 3.5 && T < 5.)
		{
			StationErrorM = FMath::Min(StationErrorM, GapM);
		}
		const double SeparationM = FVector::Dist(Craft.GetActorLocation(), Leader.GetActorLocation()) * .01;
		if (T >= 5. && T < 10.5)
		{
			PeakStationErrorM = FMath::Max(PeakStationErrorM, GapM);
			ClosestWingM = FMath::Min(ClosestWingM, SeparationM);
		}
		if (!Picture && T < NextSample)
		{
			return;
		}
		const double GroundM = Body.HeightAboveGroundM(Craft.GetActorLocation());
		LowestM = FMath::Min(LowestM, GroundM);
		auto Point = MakeShared<FJsonObject>();
		Point->SetStringField(TEXT("pass"), Label());
		Point->SetStringField(TEXT("cue"), Craft.FlightCue());
		Point->SetNumberField(TEXT("time_s"), T);
		Point->SetNumberField(TEXT("frame_ms"), 1000. * Dt);
		Point->SetNumberField(TEXT("ground_m"), GroundM);
		Point->SetNumberField(TEXT("speed_mps"), Craft.Velocity().Size() * .01);
		Point->SetNumberField(TEXT("leader_mps"), Leader.SpeedMps());
		Point->SetNumberField(TEXT("bank_deg"), Bank);
		Point->SetNumberField(TEXT("air"), Craft.AirDensity());
		Point->SetNumberField(TEXT("station_error_m"), GapM);
		Point->SetNumberField(TEXT("separation_m"), SeparationM);
		Point->SetNumberField(TEXT("gear"), Rig.LastGear);
		Point->SetNumberField(TEXT("ramp"), Rig.LastRamp);
		Point->SetNumberField(TEXT("stroke_cm"), Rig.LastStrokeM * 100.);
		if (const auto* Lift = Rig.LiftDrives())
		{
			Point->SetNumberField(TEXT("lift_doors"), Lift->Aperture());
			Point->SetNumberField(TEXT("lift_thrust"), Lift->Thrust());
			Point->SetNumberField(TEXT("wash"), Lift->Wash());
			Point->SetNumberField(TEXT("puffs"), Lift->Cards());
			Point->SetNumberField(TEXT("jets"), Lift->JetsDrawn());
		}
		if (Picture)
		{
			const FString File = FString(Picture) + TEXT(".png");
			FScreenshotRequest::RequestScreenshot(Directory / File, false, false);
			Point->SetStringField(TEXT("image"), File);
			Images.Add(File);
			UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] %s at %.2fs +%.1fm / %.1fm/s / %.1fdeg / gear %.2f ramp %.2f"),
				*File, T, GroundM, Craft.Velocity().Size() * .01, Bank, Rig.LastGear, Rig.LastRamp);
		}
		Samples.Add(MakeShared<FJsonValueObject>(Point));
		NextSample = T + .093;
	}

	void DeliveryChecks()
	{
		Check(bGearDown && bUnloaded && bDoorSafe, TEXT("gear deployed and cargo ramp open only at rest"));
		Check(HighestStrokeM > .012 && HighestStrokeM < .081, FString::Printf(TEXT("peak strut travel %.2f cm"), HighestStrokeM * 100.));
		const FSpaceShipExterior& Rig = Subject->Exterior;
		Check(Subject->LandedFor >= 20. && Rig.LastGear < .001 && Rig.LastRamp < .001 && LowestM > 0.22,
			FString::Printf(TEXT("cleared ground by %.2fm and departed with doors secured"), LowestM));
	}

	void Next(ACameraActor& Camera)
	{
		Camera.DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		if (Subject.IsValid())
		{
			Subject->Destroy();
			Subject.Reset();
		}
		Pass = Pass >= EPass::Recovery ? EPass::Finish : static_cast<EPass>(static_cast<int32>(Pass) + 1);
		Timer = 0.;
		Save(false);
	}
};

#include "SpaceRaiderMeadow.inl"

namespace
{
	// Travel along the inboard edge of the port display, in front of
	// the seated pilot. The wide end includes the whole display. The
	// close end looks across the cooling key and the arriving index finger.
	template<typename SetLens>
	void FollowWyvernFinger(const FTransform& Panel, double Alpha, SetLens&& Lens)
	{
		const FVector From=Panel.TransformPosition({23.25-1.9*Alpha,-2.1-10.8*Alpha,-.8+2.1*Alpha});
		const FVector To=Panel.TransformPosition({.4,.5+3.07*Alpha,-.3-3.53*Alpha});
		Lens(From*.01,To*.01,static_cast<float>(93.-11.*Alpha));
	}

	// Capture solved sockets on the rendered pilot, in the same ship-local
	// frame as the control geometry. Keep the measured and desired locations
	// separate. A callback firing on its own does not demonstrate contact.
	struct FHelmPilotHand
	{
		FVector Wrist;
		FVector Target;
		FVector IndexTip;
		FVector ThumbPad;
		FVector ThumbKey;

		FHelmPilotHand(const ASpaceShip& Leader, const USkeletalMeshComponent& Mesh,
			const USpaceAnimInstance& Animator, const bool bRight)
		{
			const auto Bone = [&Leader, &Mesh](const FName Name)
			{
				return Leader.ToShipM(Mesh.GetSocketLocation(Name)) * 100.;
			};
			Wrist = Bone(bRight ? TEXT("hand_r") : TEXT("hand_l"));
			Target = Leader.ToShipM(bRight ? Animator.BpShipRightHandTargetCm : Animator.BpShipLeftHandTargetCm) * 100.;
			const FVector Last = Bone(bRight ? TEXT("index_03_r") : TEXT("index_03_l"));
			const FVector Middle = Bone(bRight ? TEXT("index_02_r") : TEXT("index_02_l"));
			IndexTip = Last + (Last - Middle).GetSafeNormal() * 2.3;
			// Estimate the thumb pad using a patch of the reference glove
			// expressed in the anatomical frame of the last two joints.
			// The key position is measured separately on the moving cap.
			const FVector Distal = Bone(bRight ? TEXT("thumb_03_r") : TEXT("thumb_03_l"));
			const FVector Base = Bone(bRight ? TEXT("thumb_02_r") : TEXT("thumb_02_l"));
			const FVector Knuckle = Bone(bRight ? TEXT("middle_01_r") : TEXT("middle_01_l"));
			const auto Centre = wyvern::helm::ThumbPatchCm(bRight);
			const FVector Patch(Centre.x,Centre.y,Centre.z);
			ThumbPad = Distal + FRotationMatrix::MakeFromXY(Distal - Base,Knuckle - Wrist).ToQuat().RotateVector(Patch);
			ThumbKey = Leader.ThumbKeyCentreCm(bRight);
		}

		double Error() const { return FVector::Dist(Wrist, Target); }
		double ThumbError() const { return FVector::Dist(ThumbPad,ThumbKey); }

		void Write(FJsonObject& Data, const FString& Side) const
		{
			Data.SetNumberField(Side + TEXT("_error_cm"), Error());
			Data.SetStringField(Side + TEXT("_wrist_cm"), Wrist.ToString());
			Data.SetStringField(Side + TEXT("_target_cm"), Target.ToString());
			Data.SetStringField(Side + TEXT("_index_est_cm"), IndexTip.ToString());
			if (!ThumbKey.IsZero())
			{
				Data.SetStringField(Side + TEXT("_thumb_est_cm"),ThumbPad.ToString());
				Data.SetStringField(Side + TEXT("_cap_cm"),ThumbKey.ToString());
				Data.SetNumberField(Side + TEXT("_thumb_error_cm"),ThumbError());
			}
		}
	};
}

void ASpaceGameMode::BeginRaiderAirTest()
{
	bNoSkirmish = true;
	Phase = EShotPhase::Finished;
	RaiderAirRun = MakeShared<FRaiderAirRun>();
	if (FParse::Param(FCommandLine::Get(), TEXT("RecordFlightAudio")))
	{
		RaiderAirRun->Take = MakeUnique<FSpaceWyvernRecorder>();
	}
	RaiderAirRun->bHelmOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderHelmTest"));
	RaiderAirRun->bCheckMouseStick = FParse::Param(FCommandLine::Get(), TEXT("CheckMouseStick"));
	RaiderAirRun->bCheckFaceplate = RaiderAirRun->bHelmOnly && FParse::Param(FCommandLine::Get(),TEXT("CheckFaceplate"));
	RaiderAirRun->Plate.bReference = FParse::Param(FCommandLine::Get(),TEXT("NoWyvernFaceplate"));
	RaiderAirRun->bCheckHover = FParse::Param(FCommandLine::Get(), TEXT("CheckHover"));
	RaiderAirRun->bCheckWash = FParse::Param(FCommandLine::Get(), TEXT("CheckWash"));
	RaiderAirRun->bCheckFinish = FParse::Param(FCommandLine::Get(), TEXT("CheckFinish"));
	RaiderAirRun->bCheckShade = FParse::Param(FCommandLine::Get(), TEXT("CheckShade"));
	RaiderAirRun->bCheckAero = FParse::Param(FCommandLine::Get(), TEXT("CheckAero"));
	RaiderAirRun->bPadOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderPadTest"));
	RaiderAirRun->bCourseOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderCourseTest"));
	RaiderAirRun->bCabinOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderCabinTest"));
	RaiderAirRun->bCheckHab = FParse::Param(FCommandLine::Get(), TEXT("CheckHab"));
	RaiderAirRun->bDeckOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderDeckTest"));
	RaiderAirRun->bFitterOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderFitterTest"));
	RaiderAirRun->bGlassOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderGlassTest"));
	RaiderAirRun->bTouchdownOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderTouchdownTest"));
	RaiderAirRun->bSeatOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderSeatTest"));
	RaiderAirRun->bCheckNavigator = FParse::Param(FCommandLine::Get(), TEXT("CheckNavigator"));
	RaiderAirRun->bCheckTransfer = !RaiderAirRun->bCheckNavigator && FParse::Param(FCommandLine::Get(),TEXT("CheckTransfer"));
	RaiderAirRun->bTerrainOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderTerrainTest"));
	RaiderAirRun->bCourierOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderCourierTest"));
	RaiderAirRun->bEntryOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderEntryTest"));
	RaiderAirRun->bTransitOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderTransitTest"));
	RaiderAirRun->bCheckReturn = FParse::Param(FCommandLine::Get(), TEXT("CheckReturn"));
	RaiderAirRun->bFieldOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderFieldTest"));
	RaiderAirRun->bPortraitOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderPortraitTest"));
	RaiderAirRun->bCheckDrive = RaiderAirRun->bPortraitOnly && FParse::Param(FCommandLine::Get(), TEXT("CheckDrive"));
	RaiderAirRun->bYawOnly = FParse::Param(FCommandLine::Get(), TEXT("RaiderAirTest")) &&
		FParse::Param(FCommandLine::Get(), TEXT("CheckYaw"));
	if (RaiderAirRun->bYawOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Yaw;
	}
	else if (RaiderAirRun->bPortraitOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Portrait;
	}
	else if (RaiderAirRun->bFieldOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Field;
	}
	else if (RaiderAirRun->bTransitOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Transit;
	}
	else if (RaiderAirRun->bEntryOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Entry;
	}
	else if (RaiderAirRun->bCourierOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Courier;
	}
	else if (RaiderAirRun->bTerrainOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Terrain;
	}
	else if (RaiderAirRun->bSeatOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Seat;
	}
	else if (RaiderAirRun->bTouchdownOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Touchdown;
	}
	else if (RaiderAirRun->bGlassOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Glass;
	}
	else if (RaiderAirRun->bFitterOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Fitter;
	}
	else if (RaiderAirRun->bDeckOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Deck;
	}
	else if (RaiderAirRun->bCabinOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Cabin;
	}
	else if (RaiderAirRun->bCourseOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Course;
		RaiderAirRun->bHighCourse = FParse::Param(FCommandLine::Get(), TEXT("UpperCourse"));
		RaiderAirRun->bCheckReplay = FParse::Param(FCommandLine::Get(), TEXT("CheckReplay"));
		RaiderAirRun->bExpectProjection = !FParse::Param(FCommandLine::Get(), TEXT("NoCourseProjection"));
	}
	else if (RaiderAirRun->bHelmOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Helm;
	}
	else if (RaiderAirRun->bPadOnly)
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Pad;
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("RaiderAirTest")) && (FParse::Param(FCommandLine::Get(), TEXT("CheckMeadow"))
		|| FParse::Param(FCommandLine::Get(), TEXT("CheckOrbitalDescent"))))
	{
		RaiderAirRun->Pass = FRaiderAirRun::EPass::Meadow;
		RaiderAirRun->bOrbitalApproach = FParse::Param(FCommandLine::Get(), TEXT("CheckOrbitalDescent"));
		RaiderAirRun->Meadow = MakeShared<FSpaceMeadowFilm>();
		RaiderAirRun->Meadow->bOrbit = RaiderAirRun->bOrbitalApproach;
		RaiderAirRun->Meadow->bStills = !RaiderAirRun->bOrbitalApproach || !FParse::Param(FCommandLine::Get(), TEXT("FlightTimingOnly"));
	}
	FString& Directory = RaiderAirRun->Directory;
	if (!FParse::Value(FCommandLine::Get(), TEXT("RaiderAirDir="), Directory, false) || Directory.IsEmpty())
	{
		Directory = FPaths::ProjectSavedDir() / (RaiderAirRun->bOrbitalApproach ? TEXT("RaiderOrbitalTest") : RaiderAirRun->Meadow ? TEXT("RaiderMeadowTest")
			: RaiderAirRun->bYawOnly ? TEXT("RaiderYawTest")
			: RaiderAirRun->bPortraitOnly ? TEXT("RaiderPortraitTest")
			: RaiderAirRun->bFieldOnly ? TEXT("RaiderFieldTest")
			: RaiderAirRun->bTransitOnly ? TEXT("RaiderTransitTest")
			: RaiderAirRun->bEntryOnly ? TEXT("RaiderEntryTest")
			: RaiderAirRun->bCourierOnly ? TEXT("RaiderCourierTest")
			: RaiderAirRun->bTerrainOnly ? TEXT("RaiderTerrainTest")
			: RaiderAirRun->bSeatOnly ? TEXT("RaiderSeatTest")
			: RaiderAirRun->bTouchdownOnly ? TEXT("RaiderTouchdownTest")
			: RaiderAirRun->bGlassOnly ? TEXT("RaiderGlassTest")
			: RaiderAirRun->bFitterOnly ? TEXT("RaiderFitterTest")
			: RaiderAirRun->bDeckOnly ? TEXT("RaiderDeckTest")
			: RaiderAirRun->bCabinOnly ? TEXT("RaiderCabinTest")
			: RaiderAirRun->bCourseOnly ? TEXT("RaiderCourseTest")
			: RaiderAirRun->bHelmOnly ? TEXT("RaiderHelmTest")
			: RaiderAirRun->bPadOnly ? TEXT("RaiderPadTest") : TEXT("RaiderAirTest"));
	}
	Directory = FPaths::ConvertRelativePathToFull(Directory);
	IFileManager::Get().MakeDirectory(*Directory, true);
	if (!StartAt(Outpost, true) || !Walker || !Ship || !Battle || !Camera)
	{
		RaiderAirRun->Check(false, TEXT("outpost, player, ship, battle and camera available"));
		RaiderAirRun->Exit();
		RaiderAirRun.Reset();
		return;
	}
	Walker->Script = ASpaceCharacter::FCommands();
	UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] Writing to %s"), *Directory);
}

void ASpaceGameMode::TickRaiderAirTest(const float DeltaSeconds)
{
	using EPass = FRaiderAirRun::EPass;
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto End = [this, &Run]()
	{
		if (Run.bStoresSaved)
		{
			MenuStack.Close();
			PlayerPack = Run.SavedPack;
			Economy.Hold() = Run.SavedHold;
		}
		Run.Exit();
		RaiderAirRun.Reset();
	};
	Run.Timer += DeltaSeconds;
	if (!PC || !IsValid(Ship) || !IsValid(Walker) || !IsValid(Battle) || !IsValid(Camera)
		|| Run.Timer > (Run.bOrbitalApproach ? 255. : Run.bFitterOnly ? 194. : Run.bCourseOnly ? 135. : 65.))
	{
		Run.Check(false, TEXT("test has all required actors and pass completed in time"));
		End();
		return;
	}
	if (Run.Take && (TestPhase != 0 || !Run.FieldCm.IsZero()))
	{
		Run.Take->Observe(*Ship, *PC, DeltaSeconds);
	}
	// -RaiderClips=2,3 uses the per-phase clock. Keep the telemetry and
	// the normal screenshot contract intact when requesting a motion clip.
	if (Run.Pass != EPass::Finish && TestPhase > 0 && !Run.Meadow)
	{
		SpaceReview::Tick(TestPhase,Run.Timer,Run.Directory);
	}
	if (Run.Pass == EPass::Finish)
	{
		if (Run.Timer >= 1. && !FScreenshotRequest::IsScreenshotRequested())
		{
			// Drain asynchronous PNG writes before checking the final file.
			SpaceReview::Finish();
			const int32 Count = Run.Meadow ? Run.Meadow->PhotoCount() : Run.bYawOnly ? 10 : Run.bCheckDrive ? 28 : Run.bPortraitOnly ? (Run.bCheckAero ? 30 : 18) : Run.bFieldOnly ? (Run.bCheckHover ? 21 : 18) :
				Run.bTransitOnly ? (Run.bCheckReturn ? 30 : 24) : Run.bEntryOnly ? 12 :
				Run.bCourierOnly ? 16 : Run.bTerrainOnly ? 8 : Run.bSeatOnly ? (Run.bCheckNavigator ? 25 : Run.bCheckTransfer ? 32 : 15) : Run.bTouchdownOnly ? 9 :
				Run.bGlassOnly ? (Run.bCheckShade ? 16 : Run.bCheckFinish ? 12 : 8)
				: Run.bFitterOnly ? 8 : Run.bDeckOnly ? 14 : Run.bCabinOnly ? (Run.bCheckHab ? 21 : 13)
				: Run.bCourseOnly ? (Run.bCheckReplay ? 16 : 9) : Run.bHelmOnly ? (Ship && Ship->ThumbControls().X >= 0. ? 16 : 14)
					+ (Run.bCheckMouseStick ? 2 : 0) + (Run.bCheckFaceplate ? 16 : 0) : Run.bPadOnly ? 7 : 12;
			Run.Check(Run.Images.Num() == Count, FString::Printf(TEXT("requested %d of %d pictures"), Run.Images.Num(), Count));
			for (const FString& File : Run.Images)
			{
				Run.Check(IFileManager::Get().FileSize(*(Run.Directory / File)) > 2048, File);
			}
			End();
		}
		return;
	}
	// SetViewTarget doesn't catch a cut between two lenses on the same
	// mount. Compare only what this script moves in this tick, excluding
	// the craft's own flight and the camera's ordinary follow animation.
	AActor* PreviousView = PC->GetViewTarget();
	const bool bShipExternal = Ship->IsThirdPersonCamera();
	const bool bWalkerExternal = Walker->bThirdPerson;
	const FTransform Before = PreviousView ? PreviousView->GetActorTransform() : FTransform::Identity;
	const float OldFov = Camera->GetCameraComponent()->FieldOfView;
	Run.bScriptedCut = false;
	ON_SCOPE_EXIT
	{
		if (!RaiderAirRun || !PC->PlayerCameraManager) { return; }
		AActor* ViewActor = PC->GetViewTarget();
		if (!IsValid(ViewActor)) { return; }
		const bool bLens = ViewActor==Camera;
		const bool bSwitched = PreviousView!=ViewActor || (ViewActor==Ship && bShipExternal!=Ship->IsThirdPersonCamera())
			|| (ViewActor==Walker && bWalkerExternal!=Walker->bThirdPerson);
		const double JumpCm = bLens ? FMath::Max(124.,3600.*DeltaSeconds) : 550.;
		const bool bJump = FVector::DistSquared(ViewActor->GetActorLocation(),Before.GetLocation())>FMath::Square(JumpCm)
			|| Before.GetRotation().AngularDistance(ViewActor->GetActorQuat())>FMath::DegreesToRadians(12.)
			|| (bLens && FMath::Abs(Camera->GetCameraComponent()->FieldOfView-OldFov)>4.5f);
		if (Run.bScriptedCut || bSwitched || bJump)
		{
			if (!PC->PlayerCameraManager->bGameCameraCutThisFrame)
			{
				PC->PlayerCameraManager->SetGameCameraCutThisFrame();
			}
			++Run.CameraCuts;
		}
	};
	if (Run.Meadow)
	{
		auto& Film=*Run.Meadow;
		if (TestPhase==0)
		{
			if (!StandingReady(DeltaSeconds,TEXT("raider-meadow"))) { return; }
			if (!Planet || !SpaceShips::Has(TEXT("wyvern_v7")))
			{
				Run.Check(false,TEXT("Arden and Wyvern available"));
				Run.Next(*Camera);
				return;
			}
			if (Ship->Class().Id!=TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
			// Seat at the pad so the entry animation never interpolates between distant sites.
			Ship->SeatPilot(Walker);
			Walker->SetShip(Ship);
			Ship->Script=ASpaceShip::FCommands();
			PC->SetViewTarget(Ship);
			TestPhase=1;
			Run.Timer=0.;
			return;
		}
		if (!Planet || !Ship->HasPilot() || (Film.bInserted && (Ship->IsLanded() || Ship->AltitudeM()<20.)))
		{
			Film.Unbind();
			Run.Check(false,TEXT("airborne with pilot and sufficient clearance"));
			Run.Next(*Camera);
			return;
		}
		if (TestPhase==1)
		{
			if (!Film.bInserted)
			{
				if (Run.Timer<1.2 || Ship->IsSeatTransitioning()) { return; }
				Film.Insert(*Ship,*Planet);
				Run.Timer=0.;
			}
			// -RaiderClips=1 records the real arrival before the existing
			// warm-up. Phase 2 still follows the powered descent.
			SpaceReview::Tick(1,Run.Timer,Run.Directory);
			if (Run.Timer<5. || (!Planet->IsSettled() && Run.Timer<14.)) { return; }
			Run.Check(Ship->HasWyvernRefit() && Ship->HasMovingControls() && Ship->HasWyvernFaceplate()
				&& !Ship->IsDecoupled() && (Film.bOrbit ? Ship->AltitudeM()>149000. : Planet->VisibleSurfaceMaterial(Ship->GetActorLocation())!=nullptr),
				FString::Printf(TEXT("Wyvern over Arden after %.2f s pre-roll, settled=%d"),Run.Timer,Planet->IsSettled()));
			Film.StartWall=FPlatformTime::Seconds();
			Film.InitialCuts=Run.CameraCuts;
			Film.PostActors=FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(this,
				[this](UWorld* FlightWorld,ELevelTick,float FrameDt)
				{
					if (FlightWorld!=GetWorld() || TestPhase!=2 || !RaiderAirRun || !RaiderAirRun->Meadow
						|| !IsValid(Ship) || !IsValid(Walker) || !IsValid(Planet)) { return; }
					if (auto* PilotPC=FlightWorld->GetFirstPlayerController())
					{
						RaiderAirRun->Meadow->Observe(*RaiderAirRun,*PilotPC,*Ship,*Walker,*Planet,FrameDt);
					}
				});
			TestPhase=2;
			Run.Timer=0.;
			return;
		}
		// Native capture time follows the game clock. The ship bounds the
		// physics time of a long frame, so leave room for a slow machine.
		if (Film.bOrbit ? (Film.Recovery<4.2 && Run.Timer<230.) : (Film.FlightTime<meadow_approach::Duration && Run.Timer<48.)) { Film.Fly(*Ship,*Planet,DeltaSeconds); }
		else
		{
			Film.Complete(Run);
			Ship->Script=ASpaceShip::FCommands();
			Run.Next(*Camera);
		}
		return;
	}
	if (Run.bYawOnly)
	{
#include "SpaceRaiderYawTest.inl"
		return;
	}
	if (Run.bCheckDrive)
	{
#include "SpaceRaiderDriveTest.inl"
		return;
	}
	if (Run.bPortraitOnly)
	{
		TickRaiderPortraitTest(DeltaSeconds);
		return;
	}
	if (Run.bFieldOnly)
	{
		TickRaiderFieldTest(DeltaSeconds);
		return;
	}
	if (Run.bTransitOnly)
	{
		TickRaiderTransitTest(DeltaSeconds);
		return;
	}
	if (Run.bEntryOnly)
	{
		TickRaiderEntryTest(DeltaSeconds);
		return;
	}
	if (Run.bCourierOnly)
	{
		TickRaiderCourierTest(DeltaSeconds);
		return;
	}
	if (Run.bTerrainOnly)
	{
		TickRaiderTerrainTest(DeltaSeconds);
		return;
	}
	if (Run.bSeatOnly)
	{
		TickRaiderSeatTest(DeltaSeconds);
		return;
	}
	if (Run.bTouchdownOnly)
	{
		TickRaiderTouchdownTest(DeltaSeconds);
		return;
	}
	if (Run.bGlassOnly)
	{
		TickRaiderGlassTest(DeltaSeconds);
		return;
	}
	if (Run.bFitterOnly)
	{
		TickRaiderFitterTest(DeltaSeconds);
		return;
	}
	if (Run.bDeckOnly)
	{
		TickRaiderDeckTest(DeltaSeconds);
		return;
	}
	if (Run.bCabinOnly)
	{
		TickRaiderCabinTest(DeltaSeconds);
		return;
	}
	if (Run.bCourseOnly)
	{
		TickRaiderCourseTest(DeltaSeconds);
		return;
	}
	if (Run.bHelmOnly)
	{
		TickRaiderHelmTest(DeltaSeconds);
		return;
	}
	if (Run.bPadOnly)
	{
		TickRaiderPadTest(DeltaSeconds);
		return;
	}
	if (Run.FieldCm.IsZero())
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-air")))
		{
			return;
		}
		if (AHUD* Overlay = PC->GetHUD())
		{
			Overlay->bShowHUD = false;
		}
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < .999 ? planet::Vec3d(0., 0., 1.) : planet::Vec3d(1., 0., 0.);
		const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
		const planet::Vec3d Flat = FindClearing(SiteDir, North, 22.);
		Run.FieldCm = Planet->GroundUnder(Planet->FromPlanetM(Flat * Planet->Terrain().radiusM()));
		Run.Vertical = Planet->UpAt(Run.FieldCm);
		const FVector Day = FVector::VectorPlaneProject(PlanetUnreal::Direction(planet::normalized(SunPlace())), Run.Vertical)
			.GetSafeNormal(UE_SMALL_NUMBER, PlanetUnreal::Direction(North));
		Run.Ahead = (FVector::CrossProduct(Day, Run.Vertical) - Day * .46).GetSafeNormal();
		Run.Across = FVector::CrossProduct(Run.Vertical, Run.Ahead);
		if (SpaceShips::Has(TEXT("wyvern_v7")) && Ship->Class().Id != TEXT("wyvern_v7"))
		{
			Ship->SetClass(TEXT("wyvern_v7"));
		}
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(true);
		Run.Check(Ship->HasPilot() && Battle->Player() == Ship.Get(), TEXT("pilot at helm of formation leader"));
	}
	const bool bDelivery = Run.Pass == EPass::Delivery;
	const bool bRecovery = Run.Pass == EPass::Recovery;
	const bool bOrbit = Run.Pass == EPass::JoinOrbit;
	if (!Run.Subject.IsValid())
	{
		if (Run.Subject.IsStale())
		{
			Run.Check(false, TEXT("pilot survived until end of pass"));
			End();
			return;
		}
		Ship->Script = ASpaceShip::FCommands();
		const FVector Holding = Run.At(710., 820., 420.);
		Ship->PlaceInFlight(Planet, bDelivery || bRecovery ? Holding : Run.At(0., 0., bOrbit ? 138000. : 535.), Run.Ahead, Run.Vertical);
		const FVector At = bDelivery ? Run.At(-430., 0., 460.) : bRecovery ? Run.At(-120., 0., 280.)
			: Ship->FromShipM(FVector(-385., 70., 12.));
		const FVector Direction = bDelivery ? Run.Ahead : bRecovery ? (Run.Ahead - Run.Vertical * 1.05).GetSafeNormal() : -Run.Across;
		ASpaceRaider* Craft = GetWorld()->SpawnActor<ASpaceRaider>(At, FRotationMatrix::MakeFromXZ(Direction, Run.Vertical).Rotator());
		if (!Craft)
		{
			Run.Check(false, TEXT("pilot spawned"));
			End();
			return;
		}
		if (bDelivery)
		{
			Craft->Launch(Battle, 0, 17, ESpaceFaction::Guild, ESpaceCraftRole::Lander, Run.FieldCm);
		}
		else if (bRecovery)
		{
			Craft->Launch(Battle, 0, 31, ESpaceFaction::Kites, ESpaceCraftRole::Fighter, Run.FieldCm);
			Craft->SetVelocity(Direction * 31500.);
			Craft->Command.bActive = true;
			Craft->Command.Stance = ASpaceRaider::EStance::HoldFire;
			Craft->Command.StationCm = Run.At(700., 350., 58.);
			Craft->Command.FacingCm = Run.Ahead;
		}
		else
		{
			Craft->Launch(Battle, 0, 23, ESpaceFaction::Concord, ESpaceCraftRole::Escort);
			Craft->SetEscort(1, TEXT("Iona"), TArray<FVector>());
			Craft->SetGrade(2);
			Craft->SetVelocity(Direction * 12500.);
		}
		Battle->Adopt(Craft);
		Run.BeginPass(*Craft);
		Camera->AttachToActor(Craft, FAttachmentTransformRules::KeepWorldTransform);
		PC->SetViewTarget(Camera);
		UpdateSiteVisibility(At, true);
	}
	ASpaceRaider* Subject = Run.Subject.Get();
	if (Run.bWaiting && Run.Timer >= 2.5)
	{
		Subject->SetActorTickEnabled(true);
		Run.bWaiting = false;
	}
	const auto Look = [this, &Run](const FVector& From, const FVector& To, const float Fov)
	{
		Camera->SetActorLocationAndRotation(From, FRotationMatrix::MakeFromXZ(To - From, Run.Vertical).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Fov);
	};
	const auto CloseUp = [Subject, &Look](const FVector& EyeM, const FVector& AtM, const float Fov = 53.f)
	{
		const FTransform Pose = Subject->GetActorTransform();
		Look(Pose.TransformPositionNoScale(EyeM * 100.), Pose.TransformPositionNoScale(AtM * 100.), Fov);
	};
	const double T = Run.Time();
	const auto Capture = [this, &Run, DeltaSeconds, T](const double Time, const TCHAR* Name)
	{
		if (T >= Time && !FScreenshotRequest::IsScreenshotRequested() && !Run.Images.Contains(FString(Name) + TEXT(".png")))
		{
			Run.Record(*Ship, *Planet, DeltaSeconds, Name);
		}
	};
	if (!Run.bWaiting)
	{
		Run.Record(*Ship, *Planet, DeltaSeconds);
	}
	if (bDelivery)
	{
		if (T < 8.)
		{
			CloseUp(FVector(-24., 19., 8.), FVector(.5, 0., .7));
			Capture(6.75, TEXT("01_gear_descent"));
		}
		else if (T < 11.)
		{
			CloseUp(FVector(20., 16., 1.1), FVector(2., 0., .48), 61.f);
			Capture(9.08, TEXT("02_strut_contact"));
		}
		else if (T < 22.)
		{
			CloseUp(FVector(-23., 8., 1.2), FVector(-5., 0., .83), 64.f);
			Capture(14.4, TEXT("03_ramp_unload"));
			Capture(21.96, TEXT("04_ramp_stow"));
		}
		else if (T < 26.)
		{
			CloseUp(FVector(15., 23., -5.), FVector(0., 0., .4), 63.f);
			Capture(24.85, TEXT("05_vertical_lift"));
		}
		else
		{
			CloseUp(FVector(-27., 13., 11.), FVector(1., 0., .75), 55.f);
			Capture(28.92, TEXT("06_departure"));
		}
		if (T >= 29.6)
		{
			Run.DeliveryChecks();
			Run.Next(*Camera);
		}
		return;
	}
	if (bRecovery)
	{
		CloseUp(FVector(-17., 16., 5.), FVector(0., 0., .75), 55.f);
		Capture(.39, TEXT("11_recovery_entry"));
		if (T > 1.4)
		{
			Subject->Command.StationCm = Run.At(1400., 300., 510.);
		}
		Capture(2.4, TEXT("12_recovery_exit"));
		if (T >= 4.)
		{
			Run.Check(Run.bClimbing && Run.LowestM > 30. && Run.LowestM < 400. && Subject->GroundClearanceM() > Run.LowestM + 60.,
				FString::Printf(TEXT("decreasing clearance triggered climb at a minimum of %.1fm"), Run.LowestM));
			Run.Next(*Camera);
		}
		return;
	}

	// The same physical join in both environments. The pilot then follows a
	// banked leader using normal orders, before a recall to its recovery point.
	ASpaceShip::FCommands Input;
	Input.Forward = T >= 5. && T < 8.2 ? 1. : 0.;
	Input.YawRad = T >= 6.5 && T < 8.45 ? .38 * DeltaSeconds : 0.;
	Input.bBrake = T >= 8.45;
	Ship->Script = Input;
	if (T < 4.)
	{
		CloseUp(FVector(-24., 16., 9.), FVector(-1.3, 0., .42), 58.f);
		Capture(1.05, bOrbit ? TEXT("09_escort_orbit") : TEXT("07_escort_air"));
	}
	else
	{
		const FVector Mid = (Subject->GetActorLocation() + Ship->GetActorLocation()) * .5;
		const FVector Aside = FVector::CrossProduct(Run.Vertical, Ship->GetActorLocation() - Subject->GetActorLocation()).GetSafeNormal();
		const FVector Span = Ship->GetActorLocation() - Subject->GetActorLocation();
		const double Distance = FMath::Max(5500., Span.Size() * 1.47);
		const FVector Centre = Mid + Span.GetSafeNormal() * 150.;
		Look(Centre + (Aside + Run.Vertical * .42) * Distance, Centre, 55.f);
		Capture(7.93, bOrbit ? TEXT("10_formation_orbit") : TEXT("08_formation_air"));
	}
	if (T >= 10.5)
	{
		Subject->Recall(Ship->FromShipM(FVector(-43., 0., 5.)));
	}
	if ((Subject->IsHome() && T > 10.5) || T > 18.)
	{
		const bool bPressure = bOrbit ? Subject->AirDensity() < .001 : Subject->AirDensity() > .55;
		if (!bOrbit)
		{
			Run.AirBankDeg = Run.BankDeg;
		}
		const bool bBanked = bOrbit ? Run.BankDeg > 15. && Run.BankDeg < 31. && Run.AirBankDeg > Run.BankDeg + 15.
			: Run.BankDeg > 43. && Run.BankDeg <= 65.;
		Run.Check(bPressure && bBanked, FString::Printf(TEXT("air %.3f, peak bank %.1f deg"), Subject->AirDensity(), Run.BankDeg));
		Run.Check(Run.StationErrorM < 7. && Run.FastestLeaderMps > 45. && Run.LowestM > 95.,
			FString::Printf(TEXT("station error %.2fm, leader %.1fm/s, minimum height %.1fm"),
				Run.StationErrorM, Run.FastestLeaderMps, Run.LowestM));
		Run.Check(Run.PeakStationErrorM < (bOrbit ? 110. : 58.) && Run.ClosestWingM > 50.,
			FString::Printf(TEXT("turn and brake, peak station error %.2fm, closest approach %.2fm"),
				Run.PeakStationErrorM, Run.ClosestWingM));
		Run.Check(Subject->IsHome(), FString::Printf(TEXT("returned after %.2fs"), T - 10.5));
		Run.Next(*Camera);
	}
}

namespace
{
	struct FApronCheck
	{
		int32 Residents = 0;
		int32 Underneath = 0;
		int32 OnRamp = 0;
		FString First;

		FApronCheck(const ASpaceShip& Craft, const ASpaceSite& Site)
		{
			const auto& Pad = Site.Pads()[0];
			for (const AActor* Person : Site.Folk())
			{
				const auto* Npc = Cast<ASpaceNpc>(Person);
				if (!IsValid(Npc) || Npc->IsAway() || Npc->IsDead()) { continue; }
				const FVector Gap = Npc->Feet() - Pad.CentreCm;
				if (FMath::Abs(FVector::DotProduct(Gap,Pad.Up)) > 38. || Gap.SizeSquared()>2640.*2640.) { continue; }
				++Residents;
				const FVector P = Craft.ToShipM(Npc->Feet());
				const bool bBody = P.X > -6.9 && P.X < 8.4 && FMath::Abs(P.Y) < 1.99;
				const bool bRamp = P.X >= -12. && P.X <= -6.9 && FMath::Abs(P.Y) < 1.39;
				if (bBody) { ++Underneath; }
				if (bRamp) { ++OnRamp; }
				if ((bBody || bRamp) && First.IsEmpty()) { First = Npc->Name()+TEXT(" ")+P.ToString(); }
			}
		}
		void Record(FJsonObject& Point) const
		{
			Point.SetNumberField(TEXT("apron_residents"), Residents);
			Point.SetNumberField(TEXT("under_hull"), Underneath);
			Point.SetNumberField(TEXT("under_ramp"), OnRamp);
			if (!First.IsEmpty()) { Point.SetStringField(TEXT("apron_conflict"), First); }
		}
		void Check(FRaiderAirRun& Run) const
		{
			Run.Check(!Underneath && !OnRamp,
				FString::Printf(TEXT("pad clear of walkers, %d nearby, %d under hull, %d at ramp %s"),
					Residents, Underneath, OnRamp, *First));
		}
	};
}

// Independent flight-deck check. Exercise the same screen hit map and
// callbacks as a click from the pilot's seat. The ordinary AutoQA power
// screen shot covers the ray from the pilot to that map.
void ASpaceGameMode::TickRaiderPadTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	if (!Outpost || Outpost->Pads().IsEmpty())
	{
		Run.Check(false, TEXT("test berth exists"));
		Run.Next(*Camera);
		return;
	}
	const ASpaceShip::FPad& Pad = Outpost->Pads()[0];
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-pad")))
		{
			return;
		}
		Ship->ParkOnPad(Planet, Pad);
		Ship->SnapParts(1., 1.);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->Script = ASpaceShip::FCommands();
		GetWorld()->GetFirstPlayerController()->SetViewTarget(Ship);
		Next();
		return;
	}
	const double T = Run.Timer;
	USpaceDiegeticScreenComponent* Panel = Ship->CockpitMfd(1);
	if (!Panel)
	{
		Run.Check(false, TEXT("starboard instrument present"));
		Run.Next(*Camera);
		return;
	}
	const auto Click = [&Run, Panel](const double U, const double V, const TCHAR* Expected)
	{
		FString Action;
		const bool bHit = Panel->ClickAtUV(FVector2D(U, V), &Action);
		Run.Check(bHit && Action == Expected, FString::Printf(TEXT("sent %s, received %s"), Expected, *Action));
	};
	ASpaceShip::FCommands Controls;
	const spaceflight::landing::Reading Read = Ship->ReadPad(Pad);
	const auto Snapshot = [this, &Run, &Read, T, DeltaSeconds](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture) + TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested()))
		{
			return;
		}
		auto Point = MakeShared<FJsonObject>();
		Point->SetNumberField(TEXT("phase"), TestPhase);
		Point->SetStringField(TEXT("stage"), Ship->ApproachStage());
		Point->SetNumberField(TEXT("time_s"), T);
		Point->SetNumberField(TEXT("frame_ms"), DeltaSeconds * 1000.);
		Point->SetNumberField(TEXT("gear_m"), Read.PositionM.z);
		Point->SetNumberField(TEXT("offset_m"), Read.OffsetM());
		Point->SetNumberField(TEXT("climb_mps"), Read.VelocityMps.z);
		Point->SetNumberField(TEXT("slot_s"), Ship->SlotSeconds());
		Point->SetNumberField(TEXT("stroke_cm"), Ship->GearStrokeM() * 100.);
		FApronCheck(*Ship,*Outpost).Record(*Point);
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory / File, false, false);
			Point->SetStringField(TEXT("image"), File);
			Run.Images.Add(File);
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Point));
		Run.NextSample = T + .093;
	};
	if (T >= Run.NextSample)
	{
		Snapshot();
	}
	if (TestPhase == 1)
	{
		Controls.bLook = true;
		if (TestNote == 0 && T > 1.4 && !Ship->IsSeatTransitioning())
		{
			Controls.Look = FVector2D(.6232, -.56532);
			Click(.80, .053, TEXT("mfd_tab_6"));
			++TestNote;
		}
		else if (TestNote == 1 && T > 2.)
		{
			Click(.75, .64, TEXT("mfd_com_takeoff"));
			++TestNote;
		}
		if (T > 3.)
		{
			Snapshot(TEXT("01_departure_request"));
		}
		if (T > 10.6)
		{
			Snapshot(TEXT("02_departure_ready"));
		}
		if (T > 11.3)
		{
			Run.Check(Ship->DepartureSeconds() > 0. && Ship->IsLanded() && Ship->IsRampShut(), TEXT("prepared and sealed without lifting"));
			FApronCheck(*Ship,*Outpost).Check(Run);
			Next();
		}
	}
	else if (TestPhase == 2)
	{
		Controls.Up = Read.PositionM.z < 101. && T < 7. ? 1. : 0.;
		Controls.Right = T > 1.7 && T < 3.3 ? .21 : 0.;
		Controls.bBrake = Controls.Up == 0. && T < 6.3;
		if (T > 6.6)
		{
			Controls.bLook = true;
			if (TestNote == 0)
			{
				Controls.Look = FVector2D(.6232, -.56532);
				++TestNote;
			}
			else if (TestNote == 1 && T > 7.6)
			{
				Click(.25, .64, TEXT("mfd_com_land"));
				++TestNote;
			}
			if (T > 8.7)
			{
				Snapshot(TEXT("03_reserved_pad"));
			}
			if (T > 9.6)
			{
				Run.Check(!Ship->IsLanded() && !Ship->IsAutoLanding() && Ship->HoldsPad(Pad.CentreCm) && Read.PositionM.z > 75.,
					TEXT("first press reserves the home pad while pilot retains control"));
				Click(.25, .64, TEXT("mfd_com_land"));
				Next();
			}
		}
	}
	else if (TestPhase == 3)
	{
		if (T > 1.8)
		{
			Snapshot(TEXT("04_approach"));
		}
		if (TestNote == 0 && T > 2.3)
		{
			Run.Check(Ship->IsAutoLanding(), TEXT("second press engages flight computer"));
			Controls.bBrake = true;
			++TestNote;
		}
		if (T > 3.25)
		{
			Snapshot(TEXT("05_manual_hold"));
		}
		if (T > 4.)
		{
			Run.Check(!Ship->IsAutoLanding() && Ship->HoldsPad(Pad.CentreCm), TEXT("pilot brake overrides guidance without forfeiting slot"));
			Controls.bAutoLand = true;
			Next();
		}
	}
	else
	{
		Run.HighestStrokeM = FMath::Max(Run.HighestStrokeM, Ship->GearStrokeM());
		if (Read.PositionM.z < 12. && !Ship->IsLanded())
		{
			Snapshot(TEXT("06_approach_final"));
		}
		if (Ship->IsLanded() && !Ship->IsAutoLanding())
		{
			Run.bGearDown = Ship->IsGearDown();
			Run.LowestM = FMath::Min(Run.LowestM, T);
			if (T > Run.LowestM + .8)
			{
				Snapshot(TEXT("07_berth_landed"));
			}
		}
		if (T > Run.LowestM + 1.4 || T > 36.)
		{
			Run.Check(Ship->IsLanded() && Run.bGearDown && !Ship->HoldsPad(Pad.CentreCm), TEXT("touchdown on gear, slot released"));
			Run.Check(Read.OffsetM() < 1.5 && FMath::Abs(Read.PositionM.z) < .35,
				FString::Printf(TEXT("centre error %.2fm, height error %.2fm"), Read.OffsetM(), Read.PositionM.z));
			Run.Check(Run.HighestStrokeM > .006, FString::Printf(TEXT("struts compressed %.2fcm"), Run.HighestStrokeM * 100.));
			FApronCheck(*Ship,*Outpost).Check(Run);
			Run.Next(*Camera);
		}
	}
	Ship->Script = Controls;
}

// Use normal look deltas, clicks, wheel detents and flight inputs. A static
// camera is used only for the grip and engine closeups. All switches, the
// MFD breaker and the banked flight shot use the actual seated player's view.
void ASpaceGameMode::TickRaiderHelmTest(const float DeltaSeconds)
{
	namespace H = wyvern::helm;
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.MinTipErrorCm = 1.e8;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-helm")))
		{
			return;
		}
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false, TEXT("test berth and Wyvern V7 available"));
			Run.Next(*Camera);
			return;
		}
		if (Ship->Class().Id != TEXT("wyvern_v7"))
		{
			Ship->SetClass(TEXT("wyvern_v7"));
		}
		Ship->ParkOnPad(Planet, Outpost->Pads()[0]);
		Ship->SnapParts(1., 1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin, 1);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->Script = ASpaceShip::FCommands();
		PC->SetViewTarget(Ship);
		Next();
		if (Run.bCheckFaceplate) { TestPhase=20; }
		return;
	}

	const USpaceAnimInstance* Animator = Walker->Animation();
	const USkeletalMeshComponent* BodyMesh = Walker->GetMesh();
	if (!Animator || !BodyMesh || !Ship->HasMovingControls() || !Ship->CockpitMfd(0) || !Ship->CockpitMfd(1))
	{
		Run.Check(false, TEXT("requires the V3 refit, both MFDS and the animated player"));
		Run.Next(*Camera);
		return;
	}
	const double T = Run.Timer;
	const FHelmPilotHand Left(*Ship, *BodyMesh, *Animator, false);
	const FHelmPilotHand Right(*Ship, *BodyMesh, *Animator, true);
	const auto Record = [this, &Run, &Left, &Right, DeltaSeconds, T, PC, BodyMesh](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture) + TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested()))
		{
			return;
		}
		auto Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("phase"), TestPhase);
		Data->SetNumberField(TEXT("time_s"), T);
		Data->SetNumberField(TEXT("frame_ms"), DeltaSeconds * 1000.);
		Data->SetNumberField(TEXT("speed_mps"), Ship->SpeedMps());
		Data->SetNumberField(TEXT("bank_deg"), Run.BankDeg);
		Data->SetNumberField(TEXT("governor"), Ship->Handling().Governor);
		Data->SetNumberField(TEXT("hold_mps"), Ship->Handling().HoldMps);
		Data->SetNumberField(TEXT("button"), Ship->FocusedCockpitSwitch());
		Data->SetStringField(TEXT("action"), Ship->CockpitSwitchAction());
		Data->SetBoolField(TEXT("touch"), Ship->IsTouchingMfd());
		Data->SetNumberField(TEXT("boost_press"),Ship->ThumbControls().X);
		Data->SetNumberField(TEXT("hold_press"),Ship->ThumbControls().Y);
		Data->SetNumberField(TEXT("stick_x"),Ship->Steering().X);
		Data->SetNumberField(TEXT("stick_y"),Ship->Steering().Y);
		Data->SetBoolField(TEXT("stick_active"),Ship->Steering().Active);
		Data->SetBoolField(TEXT("stick_latched"),Ship->Steering().Latched);
		if (Run.bCheckFaceplate && Ship->TransferEquipment())
		{
			const auto& Wheel=Ship->TransferEquipment()->Governor;
			const auto* Panel=Ship->CockpitMfd(0);
			const auto* Dial=Ship->CockpitKey(H::Limit);
			Data->SetBoolField(TEXT("plate"),Ship->HasWyvernFaceplate());
			Data->SetBoolField(TEXT("type_sheet"),Ship->InstrumentType()!=nullptr);
			Data->SetBoolField(TEXT("power_on"),Ship->IsPowerPlantOnline());
			Data->SetBoolField(TEXT("grasp"),Wheel.Active);
			Data->SetNumberField(TEXT("wheel_sec"),Wheel.Age);
			Data->SetNumberField(TEXT("twist_deg"),Wheel.TwistDeg);
			Data->SetNumberField(TEXT("offset_cm"),Wheel.PadCm);
			Data->SetNumberField(TEXT("feedback"),Ship->FocusedCockpitPress());
			Data->SetNumberField(TEXT("approach"),Panel->MfdApproach());
			Data->SetNumberField(TEXT("contact_sec"),Panel->MfdContactSeconds());
			Data->SetStringField(TEXT("hover"),Panel->HoveredButtonId());
			Data->SetBoolField(TEXT("rapid"),Ship->CoolingLoop().Rapid);
			if (Dial)
			{
				const auto Local=Panel->GetRelativeTransform().InverseTransformRotation(Dial->GetRelativeTransform().GetRotation());
				const FVector Place=Dial->GetRelativeTransform().TransformPosition(FVector(2.45,0.,Wheel.PadCm));
				const FVector Surface=Dial->GetRelativeTransform().InverseTransformPosition(Left.IndexTip);
				Run.Plate.DialDegrees=FMath::RadiansToDegrees(FMath::Atan2(-Local.GetUpVector().Y,Local.GetUpVector().Z));
				Data->SetNumberField(TEXT("dial_deg"),Run.Plate.DialDegrees);
				Data->SetNumberField(TEXT("error_cm"),FVector::Distance(Place,Left.IndexTip));
				Data->SetStringField(TEXT("surface_cm"),Surface.ToString());
			}
		}
		if (Run.MinTipErrorCm < 1.e7)
		{
			Data->SetNumberField(TEXT("best_fingertip_cm"), Run.MinTipErrorCm);
		}
		Left.Write(*Data, TEXT("left"));
		Right.Write(*Data, TEXT("right"));
		if (Picture)
		{
			// Observer close-ups are deliberately different from the pilot's own view.
			const bool bObserver = PC->GetViewTarget()==Camera;
			Data->SetStringField(TEXT("view"), bObserver ? TEXT("observer") :
				PC->GetViewTarget()==Ship && !Ship->IsThirdPersonCamera() ? TEXT("pilot") : TEXT("other"));
			const bool bHoldShot = File.StartsWith(TEXT("13b_"));
			const bool bBoostShot = File.StartsWith(TEXT("14b_"));
			if ((TestPhase>=9 && TestPhase<=11) || bHoldShot || bBoostShot)
			{
				// Use the solved body pose. Keep the lens ahead of
				// the suit, the skull outside the frame and each tested contact inside.
				const auto* Lens = Camera->GetCameraComponent();
				const auto Local = Lens->GetComponentTransform().GetRelativeTransform(Ship->GetActorTransform());
				const auto HeadCm = Local.InverseTransformPosition(Ship->ToShipM(BodyMesh->GetSocketLocation(TEXT("head")))*100.);
				const double NeckX = Ship->ToShipM(BodyMesh->GetSocketLocation(TEXT("neck_01"))).X*100.;
				const double AheadCm = Local.GetLocation().X-NeckX;
				const double Half = FMath::DegreesToRadians(.5*Lens->FieldOfView);
				const double Vertical = FMath::Atan(FMath::Tan(Half)*.5625);
				const double OutsideCm = FMath::Max(
					FMath::Abs(HeadCm.Y)*FMath::Cos(Half)-HeadCm.X*FMath::Sin(Half),
					FMath::Abs(HeadCm.Z)*FMath::Cos(Vertical)-HeadCm.X*FMath::Sin(Vertical));
				const auto Framed = [&](const FVector& PointCm)
				{
					const FVector P = Local.InverseTransformPosition(PointCm);
					return P.X>2.5 && FMath::Max(FMath::Abs(P.Y), FMath::Abs(P.Z)/.5625) < .92*P.X*FMath::Tan(Half);
				};
				const auto InFrame = [&](const FHelmPilotHand& Hand)
				{
					return (bHoldShot || bBoostShot || Framed(Hand.Wrist)) &&
						(Hand.ThumbKey.IsZero() ? !bHoldShot && !bBoostShot : Framed(Hand.ThumbKey) && Framed(Hand.ThumbPad));
				};
				const bool bFramed = (TestPhase==11 || bHoldShot || InFrame(Left))
					&& (TestPhase==10 || bBoostShot || InFrame(Right));
				Data->SetNumberField(TEXT("lens_ahead_cm"),AheadCm);
				Data->SetNumberField(TEXT("head_beyond_frame_cm"),OutsideCm);
				Data->SetBoolField(TEXT("contact_framed"),bFramed);
				Run.Check(bObserver && bFramed && AheadCm>14. && OutsideCm>10.
					&& BodyMesh->DoesSocketExist(TEXT("head")) && BodyMesh->DoesSocketExist(TEXT("neck_01")),
					FString::Printf(TEXT("%s observer %d, lens ahead %.1f cm, head clear %.1f cm, framed %d"),
						Picture,bObserver,AheadCm,OutsideCm,bFramed));
			}
			FScreenshotRequest::RequestScreenshot(Run.Directory / File, false, false);
			Data->SetStringField(TEXT("image"), File);
			Run.Images.Add(File);
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
		Run.NextSample = Run.bCheckFaceplate && TestPhase>=20 ? T : T + .061;
	};
	const auto CabinView = [this, PC](const FVector& FromM, const FVector& ToM, const float Fov,
		const FVector& FrameUp = FVector::UpVector)
	{
		if (PC->GetViewTarget() != Camera)
		{
			Camera->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
			PC->SetViewTarget(Camera);
			if (AHUD* Overlay = PC->GetHUD())
			{
				Overlay->bShowHUD = false;
			}
		}
		Camera->SetActorRelativeLocation(FromM * 100.);
		Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(ToM - FromM, FrameUp).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Fov);
	};
	const bool bGrips = Ship->ThumbControls().X >= 0.;
	const FVector Up = Ship->GetActorQuat().UnrotateVector(Planet->UpAt(Ship->GetActorLocation()));
	Run.BankDeg = FMath::RadiansToDegrees(FMath::Atan2(Up.Y, Up.Z));
	if (T >= Run.NextSample)
	{
		Record();
	}
	ASpaceShip::FCommands Input;
	if (Run.bCheckFaceplate && TestPhase>=20)
	{
#include "SpaceRaiderFaceplateTest.inl"
	}
	else if (TestPhase == 1)
	{
		if (T >= 1.85 && !Ship->IsSeatTransitioning())
		{
			Record(TEXT("01_bank_ready"));
		}
		if (T >= 2.45)
		{
			if (Run.bCheckFaceplate)
			{
				// Use the active player camera and the two actual touch
				// planes. The speed and status glyphs must be legible with
				// the pilot's hands on the controls at the detent.
				const auto* PlayerEye=Ship->FindComponentByClass<UCameraComponent>();
				double Margin=1.;
				int32 Visible=0;
				bool bTargets=true;
				for (int32 Slot=0; Slot<2; ++Slot)
				{
					const auto* Screen=Ship->CockpitMfd(Slot);
					const auto& Keys=Screen->Buttons();
					bTargets&=Keys.Num()>=15;
					for (int32 I=0; I<Keys.Num(); ++I)
					{
						const auto& Key=Keys[I].RectUV;
						bTargets&=Key.Min.X>=0. && Key.Min.Y>=0. && Key.Max.X<=1. && Key.Max.Y<=1.;
						for (int32 J=0; J<I; ++J) { bTargets&=!Key.Intersect(Keys[J].RectUV); }
					}
					if (!PlayerEye || Run.Plate.bReference) { continue; }
					const auto Plane=Screen->GetComponentTransform().GetRelativeTransform(PlayerEye->GetComponentTransform());
					const auto Size=Screen->PhysicalSizeCm();
					const double Tangent=FMath::Tan(.5*FMath::DegreesToRadians(PlayerEye->FieldOfView));
					for (double X : {Slot ? 249. : 676.,Slot ? 367. : 816.})
					{
						for (double Y : {104.,222.})
						{
							const auto V=Plane.TransformPosition({0.,(.5-X/1024.)*Size.X,(.5-Y/640.)*Size.Y});
							const double Width=2.*V.X*Tangent;
							if (Width<=0.) { continue; }
							const double Gap=.5-FMath::Max(FMath::Abs(V.Y),FMath::Abs(V.Z)/.5625)/Width;
							Margin=FMath::Min(Margin,Gap);
							Visible+=Gap>0.;
						}
					}
				}
				Run.Check(bTargets,TEXT("PWR and STS controls disjoint and inside the touch surfaces"));
				if (!Run.Plate.bReference)
				{
					Run.Check(Visible==8 && PC->GetViewTarget()==Ship,
						FString::Printf(TEXT("normal lens %.2f, speed and ship %d/8 points, closest edge %.1f%%"),
							PlayerEye ? PlayerEye->FieldOfView : 0.f,Visible,100.*Margin));
				}
			}
			Run.Check(Ship->HasPilot() && Walker->IsSeatedInShip() && Animator->bBpShipErgonomicActive,
				TEXT("pilot uses active seated posture"));
			Run.Check(Left.Error() < 5. && Right.Error() < 5.,
				FString::Printf(TEXT("resting wrist errors left %.1f cm, right %.1f cm"), Left.Error(), Right.Error()));
			if (bGrips)
			{
				Run.Check(Left.ThumbError() < 2. && Right.ThumbError() < 2.,
					FString::Printf(TEXT("resting thumbs left %.2f cm right %.2f cm"), Left.ThumbError(), Right.ThumbError()));
			}
			Next();
		}
	}
	else if (TestPhase <= 8 || TestPhase == 13)
	{
		// Tap each control at least once. The first click shuts down both
		// displays to prove that the physical starter can revive a dark ship.
		struct FTap { int32 Key; const TCHAR* Picture; };
		static constexpr FTap Taps[] = {
			{H::None, TEXT("02_breaker")}, {H::Start, TEXT("03_restart")}, {H::Ramp, TEXT("04_seal")},
			{H::Gear, TEXT("05_gear_lock")}, {H::Cabin, TEXT("06_red_light")}, {H::Assist, TEXT("07_drift")},
			{H::Assist, nullptr}, {H::Limit, TEXT("12_speed_hold")}
		};
		const FTap& Tap = Taps[TestPhase == 13 ? 7 : TestPhase-2];
		const int32 Slot = Tap.Key == H::None ? 0 : H::Display(Tap.Key);
		const USpaceDiegeticScreenComponent* Panel = Ship->CockpitMfd(Slot);
		planet::Vec3d Local;
		if (Tap.Key==H::None)
		{
			// Locate the actual powered control. The click cuts power,
			// clearing the hit map immediately. Measure follow-through
			// against that same physical point on the now-dark glass.
			if (TestNote==0)
			{
				const auto* Key=Panel->Buttons().FindByPredicate([](const FSpaceScreenButton& B)
				{
					return B.bEnabled && B.Id==TEXT("mfd_brk_powerplant");
				});
				if (!Key || !Panel->IsPowered() || Panel->GetActiveMfdPage()!=ESpaceMfdPage::Power)
				{
					Run.Check(false,TEXT("power plant key on PWR"));
					Run.Next(*Camera);
					return;
				}
				Run.Plate.BreakerUV=Key->RectUV.GetCenter();
			}
			const auto UV=Run.Plate.BreakerUV;
			const auto Size=Panel->PhysicalSizeCm();
			Local={0.,(.5-UV.X)*Size.X,(.5-UV.Y)*Size.Y};
		}
		else { Local=H::ContactCm(Tap.Key); }
		const FVector Button = Panel->GetRelativeTransform().TransformPosition(FVector(Local.x, Local.y, Local.z));
		const FRotator AimDeg = (Button - Ship->CockpitEyeLocalM()*100.).Rotation();
		const FVector2D Want(FMath::DegreesToRadians(AimDeg.Yaw), FMath::DegreesToRadians(AimDeg.Pitch));
		Input.bLook = true;
		Input.Look = Want - Run.Aim;
		Run.Aim = Want;
		Input.Forward = Tap.Key == H::Limit && T < .58 ? .62 : 0.;
		if (TestPhase == 2 && T >= .53)
		{
			Record(Tap.Picture);
		}
		if (TestNote == 0 && T >= .76)
		{
			Run.Check(Tap.Key == H::None ? Ship->FocusedCockpitMfd() == 0 && Panel->HoveredButtonId()==TEXT("mfd_brk_powerplant")
					: Ship->FocusedCockpitSwitch() == Tap.Key,
				FString::Printf(TEXT("phase %d selected control %d, hover %s"), TestPhase, Tap.Key, *Ship->CockpitSwitchAction()));
			Input.bPanelClick = true;
			TestNote = 1;
		}
		if (T >= .87 && T <= 1.22)
		{
			const FVector& Tip = Slot == 0 ? Left.IndexTip : Right.IndexTip;
			Run.MinTipErrorCm = FMath::Min(Run.MinTipErrorCm, FVector::Dist(Tip, Button));
		}
		if (T >= 1. && Tap.Picture && TestPhase != 2)
		{
			Record(Tap.Picture);
		}
		// The full ramp stroke is 7.5 s. Keep observing the final assist
		// tap until the mechanical lock seats or its timeout expires.
		if (T >= 1.48 && (TestPhase != 8 || Ship->IsRampShut() || T > 3.5))
		{
			const bool bActuated = TestPhase == 2 ? !Ship->IsPowerPlantOnline() && !Ship->IsEnginesOnline()
				: TestPhase == 3 ? Ship->IsPowerPlantOnline() && Ship->IsEnginesOnline() && !Ship->IsDecoupled()
				: TestPhase == 4 ? !Ship->IsRampGoingOpen()
				: TestPhase == 5 ? Ship->IsGearDown() && Ship->Notice().Contains(TEXT("CARRYING"))
				: TestPhase == 6 ? Ship->CabinLightMode() == 2
				: TestPhase == 7 ? Ship->IsDecoupled()
				: TestPhase == 8 ? !Ship->IsDecoupled() && Ship->IsRampShut()
				: Ship->Handling().HoldMps > 5.;
			Run.Check(bActuated, FString::Printf(TEXT("phase %d command applied"), TestPhase));
			if (TestPhase==2)
			{
				Run.Check(!Panel->IsPowered() && Panel->Buttons().IsEmpty() && !Ship->CockpitMfd(1)->IsPowered(),
					TEXT("power cut blanks both displays and clears the PWR hit map"));
			}
			else if (TestPhase==3)
			{
				Run.Check(Panel->IsPowered() && Ship->CockpitMfd(1)->IsPowered()
					&& Panel->Buttons().ContainsByPredicate([](const FSpaceScreenButton& B)
					{
						return B.bEnabled && B.Id==TEXT("mfd_brk_powerplant");
					}),TEXT("physical starter restores both displays and active PWR controls"));
			}
			Run.Check(Run.MinTipErrorCm < 5., FString::Printf(TEXT("phase %d index to control %.2f cm"), TestPhase, Run.MinTipErrorCm));
			Next();
		}
	}
	else if (TestPhase <= 11)
	{
		if (TestPhase == 9)
		{
			// Look down through the gap between displays.
			// Keep port on the left, as in the pilot view.
			CabinView(FVector(7.28, 0., 1.17), FVector(7.08, 0., .84), 100.f, FVector::ForwardVector);
		}
		else
		{
			const double Side = TestPhase == 10 ? -1. : 1.;
			CabinView(FVector(7.16, -.01*Side, 1.03), FVector(7.01, .33*Side, .84), 59.f);
		}
		if (T >= .73)
		{
			Record(TestPhase == 9 ? TEXT("08_grips") : TestPhase == 10 ? TEXT("09_throttle") : TEXT("10_stick"));
		}
		if (T >= 1.13)
		{
			if (TestPhase == 11)
			{
				Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
				PC->SetViewTarget(Ship);
				if (AHUD* Overlay = PC->GetHUD())
				{
					Overlay->bShowHUD = true;
				}
				Run.Aim = FVector2D::ZeroVector;
			}
			Next();
		}
	}
	else if (TestPhase == 12)
	{
		Input.Up = T < 3.37 ? 1. : 0.;
		Input.Forward = T > 2.7 ? .92 : 0.;
		if (TestNote == 0)
		{
			Input.GovernorStep = -3;
			TestNote = 1;
		}
		if (T > 4.6)
		{
			Record(TEXT("11_launch"));
		}
		if (T > 5.33)
		{
			Run.Check(!Ship->IsLanded() && Ship->SpeedMps() > 20. && FMath::IsNearlyEqual(Ship->Handling().Governor, .7, .001),
				TEXT("vertical departure at 70 percent limit"));
			Next();
		}
	}
	else if (TestPhase == 14)
	{
		Input.RollRad = T > .56 && T < 1.36 ? .81*DeltaSeconds : 0.;
		if (T > 1.8)
		{
			Record(TEXT("13_bank_card"));
		}
		if (bGrips && T > 2.29)
		{
			const FVector KeyM = Right.ThumbKey*.01;
			CabinView(KeyM+FVector(.12,-.24,.12),KeyM+FVector(.006,.01,-.02),55.f);
			if (T > 2.89) { Record(TEXT("13b_hold_thumb")); }
		}
		if (T > (bGrips ? 3.23 : 2.32))
		{
			if (bGrips)
			{
				Run.Check(Ship->ThumbControls().Y > .9 && Right.ThumbError() < 2.,
					FString::Printf(TEXT("hold key latched, pad error %.2f cm"),Right.ThumbError()));
			}
			Run.Check(FMath::Abs(Run.BankDeg) > 15. && Ship->Handling().HoldMps > 5., TEXT("bank under speed hold"));
			Next();
		}
	}
	else if (TestPhase == 15)
	{
		CabinView(FVector(-16., 6.12, 3.44), FVector(-7.91, 3.74, 1.51), 61.f);
		Input.Forward = 1.;
		Input.bBurn = true;
		if (T > 1.)
		{
			Record(TEXT("14_drive"));
		}
		if (bGrips && T > 1.47)
		{
			const FVector KeyM = Left.ThumbKey*.01;
			CabinView(KeyM+FVector(.03,.25,.15),KeyM+FVector(0.,-.012,.024),54.f);
			if (T > 2.07) { Record(TEXT("14b_boost_thumb")); }
		}
		if (T > (bGrips ? 2.42 : 1.6))
		{
			if (bGrips)
			{
				Run.Check(Ship->ThumbControls().X > .9 && Left.ThumbError() < 2.,
					FString::Printf(TEXT("boost in detent, pad error %.2f cm"),Left.ThumbError()));
			}
			Run.Check(Ship->Handling().Boost > .5 && Ship->ShotsFired() == 0,
				TEXT("drive active, cockpit inputs did not fire"));
			if (Run.bCheckMouseStick)
			{
				Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
				PC->SetViewTarget(Ship);
				if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = true; }
				Next();
			}
			else { Run.Next(*Camera); }
		}
	}
	else if (TestPhase == 16)
	{
		// Feed exactly one sweep in each direction. All later frames
		// should track the same demand until the clutch or brake.
		const auto& Stick = Ship->Steering();
		Input.bPilotMouse = true;
		Input.bStickThumb = T < 1.75;
		if (TestNote==0)
		{
			Input.YawRad = .22;
			Input.PitchRad = .055;
			TestNote = 1;
		}
		if (T>1.15) { Record(TEXT("15_mouse_turn")); }
		if (T>1.47 && TestNote==1)
		{
			Run.Check(Stick.Active && !Stick.Latched && Stick.X>.65 && Stick.Y>.16,
				TEXT("thumb retains a single mouse sweep"));
			TestNote = 2;
		}
		if (T>2.25 && TestNote==2)
		{
			Run.Check(!Stick.Active && Stick.X==0. && Stick.Y==0.,TEXT("thumb release clears demand"));
			Input.bToggleStick = true;
			Input.YawRad = -.248;
			Input.PitchRad = -.032;
			TestNote = 3;
		}
		if (T>3.52) { Record(TEXT("16_mouse_latch")); }
		if (T>3.89 && TestNote==3)
		{
			Run.Check(Stick.Active && Stick.Latched && Stick.X<-.73 && Stick.Y<-.09,
				TEXT("latched turn with the thumb up"));
			TestNote = 4;
		}
		Input.bBrake = T>4.05 && T<4.62;
		if (T>4.96 && TestNote==4)
		{
			Run.Check(Stick.Active && Stick.Latched && Stick.X==0. && Stick.Y==0.,
				TEXT("no latent turn after releasing brake"));
			Input.bToggleStick = true;
			TestNote = 5;
		}
		if (T>5.54)
		{
			Run.Check(TestNote==5 && !Stick.Active && !Stick.Latched,TEXT("released into direct steering"));
			Run.Next(*Camera);
		}
	}
	Ship->Script = Input;
}

// A full timed lap using the same look ray and helm inputs as a seated player.
// -UpperCourse repeats this test above the atmosphere in the taller circuit.
// -CheckReplay adds a retry, touches both NAV controls, reverses back
// through start and races the previous lap through the first chicane.
void ASpaceGameMode::TickRaiderCourseTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-course"))) { return; }
		if (Ship->Class().Id != TEXT("wyvern_v7") && SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Ship->SetClass(TEXT("wyvern_v7"));
		}
		Run.FieldCm = Planet->GroundUnder(Ship->GetActorLocation());
		Run.Vertical = Planet->UpAt(Run.FieldCm);
		const FVector Side = FVector::VectorPlaneProject(PlanetUnreal::Direction(planet::normalized(SunPlace())), Run.Vertical)
			.GetSafeNormal(UE_SMALL_NUMBER, Ship->GetActorRightVector());
		Run.Ahead = (FVector::CrossProduct(Side, Run.Vertical) - Side * .46).GetSafeNormal();
		Ship->PlaceInFlight(Planet, Run.FieldCm + Run.Vertical * (Run.bHighCourse ? 13800000. : 57500.), Run.Ahead, Run.Vertical);
		Ship->SnapParts(0., 0.);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->Script = ASpaceShip::FCommands();
		GetWorld()->GetFirstPlayerController()->SetViewTarget(Ship);
		Next();
		return;
	}

	USpaceDiegeticScreenComponent* Panel = Ship->CockpitMfd(0);
	const FSpaceShipCourse* Exercise = Ship->FlightCourse();
	if (!Panel || (TestPhase >= 3 && !Exercise))
	{
		Run.Check(false, TEXT("instrument present and course available"));
		Run.Next(*Camera);
		return;
	}
	const FSpaceCourseProjector* Markers = Exercise ? Exercise->Projector.Get() : nullptr;
	if (Run.bCheckReplay && Exercise && !Exercise->InSurvey())
	{
		if (Markers) { Run.bAllAligned &= Markers->Aligned(*Exercise); }
		if (Exercise->bReference)
		{
			const double Gap = planet::length(Exercise->Reference.PositionM-Exercise->Clock.LastM);
			Run.bReferenceMoved |= Gap>60.;
			if (Exercise->bPilotDrawn || (!Run.bExpectProjection && Gap>65.))
			{
				if (Exercise->Recorder.Source==spaceflight::course::Trace::Personal) { ++Run.BestFrames; }
				else { ++Run.AheadFrames; }
			}
		}
	}
	const double T = Run.Timer;
	const auto Snapshot = [this, &Run, Exercise, Markers, T, DeltaSeconds](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture) + TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("phase"), TestPhase);
		Data->SetNumberField(TEXT("time_s"), T);
		Data->SetNumberField(TEXT("frame_ms"), DeltaSeconds*1000.);
		Data->SetNumberField(TEXT("ground_m"), Ship->AltitudeM());
		Data->SetNumberField(TEXT("speed_mps"), Ship->SpeedMps());
		Data->SetNumberField(TEXT("hold_mps"), Ship->Handling().HoldMps);
		Data->SetNumberField(TEXT("limit_mps"), Ship->TopSpeedMps());
		if (Exercise && !Exercise->InSurvey())
		{
			const auto& Lap = Exercise->Clock;
			Data->SetNumberField(TEXT("next"), Lap.Next);
			Data->SetNumberField(TEXT("matched"), Lap.Matched);
			Data->SetNumberField(TEXT("misses"), Lap.Misses);
			Data->SetNumberField(TEXT("score_s"), Lap.Score());
			Data->SetNumberField(TEXT("split_s"), Lap.SplitSec);
			Data->SetNumberField(TEXT("pace_s"), Exercise->Route.Time());
			Data->SetNumberField(TEXT("medal"), Lap.Medal());
			Data->SetNumberField(TEXT("bank_deg"), Run.BankDeg);
			Data->SetNumberField(TEXT("pace_distance_m"), planet::length(Lap.LastM - Lap.Rival.PositionM));
			const auto& Recorder = Exercise->Recorder;
			Data->SetNumberField(TEXT("recorded_frames"), Recorder.Current.Frames());
			Data->SetNumberField(TEXT("best_frames"), Recorder.Best.Frames());
			Data->SetNumberField(TEXT("best_s"), Recorder.Best.Score);
			Data->SetNumberField(TEXT("relative_s"), Recorder.Behind(Lap));
			Data->SetNumberField(TEXT("aid"), static_cast<int32>(Recorder.Aid));
			Data->SetNumberField(TEXT("trace"), static_cast<int32>(Recorder.Source));
			Data->SetNumberField(TEXT("approach"), static_cast<int32>(Exercise->Corner.Call));
			Data->SetNumberField(TEXT("brake_m"), Exercise->Corner.BrakeM);
			Data->SetNumberField(TEXT("gate_m"), Exercise->Corner.RemainingM);
			Data->SetNumberField(TEXT("target_mps"), Exercise->Corner.TargetMps);
			Data->SetBoolField(TEXT("showing_pilot"), Exercise->bPilotDrawn);
			Data->SetBoolField(TEXT("showing_gate"), Exercise->bBeaconDrawn);
			if (Exercise->bReference)
			{
				const auto Gap = Exercise->Reference.PositionM-Lap.LastM;
				Data->SetNumberField(TEXT("trace_m"), planet::length(Gap));
				Data->SetNumberField(TEXT("trace_ahead_m"), planet::dot(Gap,Exercise->Aircraft.Forward));
			}
			if (Markers)
			{
				Data->SetNumberField(TEXT("init_ms"), Markers->InitMs());
				Data->SetNumberField(TEXT("projection_mean_ms"), Markers->MeanMs());
				Data->SetNumberField(TEXT("projection_peak_ms"), Markers->PeakMs());
				Data->SetNumberField(TEXT("uploads"), Markers->MeshUpdates());
				Data->SetNumberField(TEXT("pilot_frames"), Markers->PilotFrames());
			}
		}
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory / File, false, false);
			Data->SetStringField(TEXT("image"), File);
			Run.Images.Add(File);
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
		Run.NextSample = T + .15;
	};
	const auto Click = [&Run, Panel](const double U, const double V, const TCHAR* Expected)
	{
		FString Action;
		const bool bHit = Panel->ClickAtUV(FVector2D(U, V), &Action);
		Run.Check(bHit && Action == Expected, FString::Printf(TEXT("sent %s, received %s"), Expected, *Action));
	};
	if (T >= Run.NextSample) { Snapshot(); }
	ASpaceShip::FCommands Input;
	const auto LookAt = [this, Panel, &Input, &Run](const double U, const double V)
	{
		const FVector Local = Panel->GetRelativeTransform().TransformPosition(FVector(0.,(.5-U)*34.,(.5-V)*22.));
		const FRotator AimDeg = (Local - Ship->CockpitEyeLocalM()*100.).Rotation();
		const FVector2D Want(FMath::DegreesToRadians(AimDeg.Yaw),FMath::DegreesToRadians(AimDeg.Pitch));
		Input.bLook = true;
		Input.Look = Want-Run.Aim;
		Run.Aim = Want;
	};
	if (TestPhase == 1)
	{
		if (T > 1.8 && !Ship->IsSeatTransitioning())
		{
			Run.Check(Ship->CourseBlocked().IsEmpty(), TEXT("manual flight ready for course"));
			Next();
		}
	}
	else if (TestPhase == 2)
	{
		const bool bTab = T < 1.2;
		const double U = bTab ? .92 : .325;
		const double V = bTab ? .053 : .884;
		LookAt(U,V);
		if ((TestNote == 0 && T >= .55) || (TestNote == 1 && T >= 2.55))
		{
			const TCHAR* Expected = TestNote == 0 ? TEXT("mfd_tab_7") : TEXT("mfd_nav_course");
			const bool bHover = Ship->FocusedCockpitMfd() == 0 && Panel->HoveredButtonId() == Expected;
			Run.Check(bHover, FString::Printf(TEXT("selected %s by ray, hover %s"), Expected, *Panel->HoveredButtonId()));
			Input.bPanelClick = bHover;
			if (!bHover) { Click(U, V, Expected); }
			++TestNote;
		}
		if (T > 1.78) { Snapshot(TEXT("01_course_nav")); }
		if (T > 3.4 && Exercise && !Exercise->InSurvey())
		{
			Run.Check(Exercise->Route.Vacuum == Run.bHighCourse && Exercise->Clock.Ready(),
				FString::Printf(TEXT("surveyed %.0fm course, pace %.2fs"), Exercise->Route.LengthM, Exercise->Route.Time()));
			Next();
		}
		else if (T > 8.)
		{
			Run.Check(false, TEXT("survey produced a flyable route"));
			Run.Next(*Camera);
		}
	}
	else if (TestPhase==3 || TestPhase==8)
	{
		const auto& Path = Exercise->Route;
		const auto& Lap = Exercise->Clock;
		const double LegSec = Lap.ElapsedSec - Lap.LastGateSec;
		if (TestPhase==8 && ((Lap.Next>=3 && LegSec>.7) || T>35.))
		{
			Run.Check(Lap.Next>=3 && Run.BestFrames>28 && Exercise->Recorder.Current.Frames()>100,
				FString::Printf(TEXT("retried %d gates, personal reference present on %d frames"),Lap.Next-1,Run.BestFrames));
			Run.Check(Run.bReplayEase && Run.bReplayBrake,TEXT("easing cue followed by brake warning under full thrust"));
			Run.Check(Run.bAllAligned && Ship->ShotsFired()==0,TEXT("course and replay axes follow moving planet, no accidental firing"));
			if (Markers)
			{
				Run.Check(Markers->MeanMs()<.35 && Markers->MeshUpdates()<=21,
					FString::Printf(TEXT("projection init %.3f ms, tick mean %.4f ms, peak %.3f ms, %d mesh uploads"),
						Markers->InitMs(),Markers->MeanMs(),Markers->PeakMs(),Markers->MeshUpdates()));
			}
			const TWeakPtr<FSpaceCourseProjector> Hardware = Exercise->Projector;
			Click(.75,.885,TEXT("mfd_nav_end"));
			Run.Check(!Ship->FlightCourse() && !Hardware.IsValid(), TEXT("course and projector released"));
			Input.bBrake = true;
			Run.Next(*Camera);
		}
		else if (Lap.Complete())
		{
			Run.Check(Lap.Misses == 0 && Lap.Matched >= 10 && Lap.Medal() >= 2,
				FString::Printf(TEXT("score %.2fs, %d aligned, %d misses, grade %d"), Lap.Score(), Lap.Matched, Lap.Misses, Lap.Medal()));
			Run.Check(Run.LowestM > 100. && Ship->ShotsFired() == 0,
				FString::Printf(TEXT("lowest clearance %.1fm, no accidental firing"), Run.LowestM));
			if (Run.bCheckReplay)
			{
				const auto& Tape = Exercise->Recorder.Current;
				Run.Check(Tape.Complete() && FMath::Abs(Tape.Score-Lap.Score())<.001 && Tape.Frames()>500,
					FString::Printf(TEXT("captured %d poses, %.3fs, score %.3fs"),Tape.Frames(),Tape.Duration,Tape.Score));
				Run.Check(Run.bReferenceMoved && Run.AheadFrames>10,
					FString::Printf(TEXT("pace pilot present on %d frames"),Run.AheadFrames));
				Run.Check(!Exercise->bPilotDrawn && !Exercise->bBeaconDrawn,TEXT("clear path after finish"));
				if (Run.bExpectProjection)
				{
					Run.Check(Markers && Markers->Registered() && Markers->MeshUpdates()<=17,TEXT("two collision-free surfaces, uploaded at most once per gate"));
				}
				else { Run.Check(!Markers,TEXT("visor fallback without material")); }
			}
			Next();
			Input.bBrake = true;
		}
		else
		{
			const double TargetMps = Path.Vacuum ? 177. : 103.;
			const auto Cue = Path.Sight(Lap.Next, Lap.LastM, TargetMps*1.43);
			const FVector ToCue = (Exercise->ToWorld(Cue.PositionM) - Ship->GetActorLocation()).GetSafeNormal();
			const FVector BodyAxis = Ship->GetActorQuat().UnrotateVector(ToCue);
			const FVector Vertical = Exercise->Anchor.GetUnitAxis(EAxis::Z);
			const double Roll = FMath::Atan2(-FVector::DotProduct(Vertical, Ship->GetActorRightVector()),
				FVector::DotProduct(Vertical, Ship->GetActorUpVector()));
			Run.BankDeg = FMath::RadiansToDegrees(Roll);
			Run.LowestM = FMath::Min(Run.LowestM, Ship->AltitudeM());
			Input.RollRad = (Cue.BankRad - Roll)*2.16*DeltaSeconds;
			Input.PitchRad = BodyAxis.Z*2.7*DeltaSeconds;
			Input.YawRad = BodyAxis.Y*2.7*DeltaSeconds;
			if (TestPhase==8)
			{
				// Follow our last run, then carry too much speed into
				// gate 2 and follow the advisory to brake for the turn.
				Input.Forward = Lap.Next>=2 ? 1. : .422;
				if (Lap.Next==1 && LegSec>3.65) { Snapshot(TEXT("14_personal")); }
				if (Lap.Next==1 && LegSec>4.6 && TestNote==0)
				{
					Input.bSwapView = true;
					TestNote = 1;
				}
				if (Lap.Next==1 && LegSec>6.24) { Snapshot(TEXT("15_chasing_best")); }
				if (Lap.Next==2)
				{
					Run.bReplayEase |= Exercise->Corner.Call==spaceflight::course::Advice::Ease;
					if (Exercise->Corner.Call==spaceflight::course::Advice::Brake)
					{
						Run.bReplayBrake = true;
						Snapshot(TEXT("16_brake"));
					}
					if (Run.bReplayBrake)
					{
						Input.Forward = .63;
						Input.bBrake = Ship->SpeedMps()>Exercise->Corner.TargetMps*1.11;
					}
				}
				Ship->Script = Input;
				return;
			}
			const double Speed = FVector::DotProduct(Ship->Velocity(), Ship->GetActorForwardVector())*.01;
			const double Hold = Ship->Handling().HoldMps;
			// Let the pace pilot lead through the opening S, then pass it.
			const double Requested = TargetMps * (Lap.Next < 2 ? .86 : 1.035);
			Input.bToggleHold = Hold > 0. ? Lap.Next >= 2 && Hold < TargetMps*.96 : Speed >= Requested;
			Input.Forward = Hold <= 0. && !Input.bToggleHold ? 1. : 0.;
			if (T > 2.6) { Snapshot(TEXT("02_timing_line")); }
			if (Lap.Next == 1 && LegSec > 3.2) { Snapshot(TEXT("03_pace")); }
			if (Lap.Next == 3 && LegSec > 1.6) { Snapshot(TEXT("04_chicane")); }
			if ((Lap.Next == 4 || Lap.Next == 10) && LegSec < 1. && TestNote != Lap.Next)
			{
				TestNote = Lap.Next;
				Input.bSwapView = true;
			}
			if (Lap.Next == 5 && LegSec > 1.8) { Snapshot(TEXT("05_chase")); }
			if (Lap.Next == 8 && LegSec > 2.) { Snapshot(TEXT("06_ridge")); }
			if (Lap.Next == spaceflight::course::Legs && LegSec > 1.) { Snapshot(TEXT("07_final")); }
		}
	}
	else if (TestPhase == 4)
	{
		Input.bBrake = true;
		if (T > .85) { Snapshot(TEXT("08_grade")); }
		if (T > 1.7)
		{
			Click(.25, .885, TEXT("mfd_nav_course"));
			Next();
		}
	}
	else if (TestPhase==5)
	{
		Input.bBrake = true;
		if (T > .55) { Snapshot(TEXT("09_retry")); }
		if (T > 1.35)
		{
			Run.Check(Exercise->Clock.Ready() && Exercise->Clock.Returning && Exercise->BestSec > 0.,
				TEXT("retry from live position preserves best lap and points back to start"));
			if (!Run.bCheckReplay)
			{
				Click(.75, .885, TEXT("mfd_nav_end"));
				Run.Check(!Ship->FlightCourse(), TEXT("course closed"));
				Run.Next(*Camera);
			}
			else
			{
				Run.Check(Exercise->Recorder.Source==spaceflight::course::Trace::Personal &&
					FMath::Abs(Exercise->Recorder.Best.Score-Exercise->BestSec)<.001 &&
					Exercise->Recorder.Current.Frames()==0,TEXT("best promoted and selected, clean recorder"));
				Run.Aim = FVector2D::ZeroVector;
				Next();
			}
		}
	}
	else if (TestPhase==6)
	{
		using spaceflight::course::Guidance;
		using ESource = spaceflight::course::Trace;
		Input.bBrake = true;
		const bool bTrace = T<3.39;
		const double U = bTrace ? .142 : .356;
		constexpr double V = .486;
		LookAt(U,V);
		const auto& Recorder=Exercise->Recorder;
		if (T>.69) { Snapshot(TEXT("10_chart")); }
		if (T>1.63) { Snapshot(TEXT("11_trace_off")); }
		if (T>5.43) { Snapshot(TEXT("12_gates_only")); }
		constexpr double Touch[] = {1.19,1.98,2.78,4.15,4.96,5.83};
		if (TestNote<UE_ARRAY_COUNT(Touch) && T>=Touch[TestNote])
		{
			const TCHAR* Expected = TestNote<3 ? TEXT("mfd_nav_trace") : TEXT("mfd_nav_aid");
			const bool bHover = Ship->FocusedCockpitMfd()==0 && Panel->HoveredButtonId()==Expected;
			Run.Check(bHover,FString::Printf(TEXT("gaze on %s, hover %s"),Expected,*Panel->HoveredButtonId()));
			Input.bPanelClick = bHover;
			if (!bHover) { Click(U,V,Expected); }
			if (TestNote==1) { Run.Check(Recorder.Source==ESource::Off,TEXT("projection off")); }
			if (TestNote==2) { Run.Check(Recorder.Source==ESource::Pace,TEXT("pace restored")); }
			if (TestNote==4) { Run.Check(Recorder.Aid==Guidance::Line,TEXT("line only")); }
			if (TestNote==5) { Run.Check(Recorder.Aid==Guidance::Gates,TEXT("gates only")); }
			++TestNote;
		}
		if (T>6.52)
		{
			Run.Check(Recorder.Source==ESource::Personal && Recorder.Aid==Guidance::Coach,
				TEXT("restored personal trace and full guidance through NAV"));
			Next();
		}
	}
	else if (TestPhase==7)
	{
		// Back through the timing plane under the player's controls.
		// No lap is scored in reverse and the ship never teleports.
		const auto& G = Exercise->Route.Rings[0];
		const FVector Mark = Exercise->ToWorld(G.CenterM-G.Forward*(G.HalfWidthM*3.15));
		const FVector Gap = (Mark-Ship->GetActorLocation())*.01;
		const FQuat Attitude = Ship->GetActorQuat();
		const FVector Want = Attitude.UnrotateVector(Gap*1.06-Ship->Velocity()*.0028);
		const FVector Stick = (Want/FMath::Max(1.,Ship->TopSpeedMps())).GetClampedToMaxSize(.74);
		Input.Forward = Stick.X;
		Input.Right = Stick.Y;
		Input.Up = Stick.Z;
		const FVector Rise = Attitude.UnrotateVector(Exercise->Anchor.GetUnitAxis(EAxis::Z));
		const FVector Axis = Attitude.UnrotateVector(Exercise->Anchor.GetUnitAxis(EAxis::X));
		Input.PitchRad = Axis.Z*DeltaSeconds*2.3;
		Input.YawRad = Axis.Y*DeltaSeconds*2.3;
		Input.RollRad = FMath::Atan2(Rise.Y,Rise.Z)*DeltaSeconds*2.3;
		if (T>2.35) { Snapshot(TEXT("13_back_through_start")); }
		if ((Gap.Size()<27. && Ship->SpeedMps()<34.) || T>15.)
		{
			Run.Check(Exercise->Clock.Ready() && !Exercise->Clock.Returning && Exercise->Recorder.Current.Frames()==0
				&& Gap.Size()<31.,FString::Printf(TEXT("back to start via reverse thrust, %.2f m from mark"),Gap.Size()));
			Next();
		}
	}
	Ship->Script = Input;
}

// Cabin route. All actions use a real on-foot F edge and the normal prompt.
// Only the initial stand marks and time of day are staged. The aisle traverse
// uses CharacterMovement and its normal door, gravity and collision queries.
void ASpaceGameMode::TickRaiderCabinTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.bWaiting = true;
		Run.ClickedSec = -1.;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-cabin"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false, TEXT("berth and V7 ship available"));
			Run.Next(*Camera);
			return;
		}
		if (Ship->Class().Id != TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet, Outpost->Pads()[0]);
		Ship->SnapParts(1., 1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin, 1);
		Ship->Script = ASpaceShip::FCommands();
		Walker->SetShip(Ship);
		Walker->SetFirstPerson(true);
		PC->SetViewTarget(Walker);
		Run.SavedPack = PlayerPack;
		Run.SavedHold = Economy.Hold();
		Run.bStoresSaved = true;
		PlayerPack.Clear();
		PlayerPack.Add(TEXT("ration"), 2);
		PlayerPack.Add(TEXT("multitool"));
		Economy.Hold().Clear();
		Next();
		return;
	}
	const FSpaceWyvernCabin* Cabin = Ship->CabinEquipment();
	if (!Cabin || !Cabin->Reader(false) || !Cabin->Reader(true))
	{
		Run.Check(false, TEXT("requires the six Wyvern cabin meshes and both interactive readers"));
		Run.Next(*Camera);
		return;
	}
	if (Run.bCheckHab && !Cabin->Bedside())
	{
		Run.Check(false,TEXT("requires the fitted berth, both drawers and climate station"));
		Run.Next(*Camera);
		return;
	}
	const bool bStand = Run.bWaiting;
	Run.bWaiting = false;
	const auto Stand = [this, PC, bStand](const double X, const double Y, const FVector& Facing, bool bShowHud = false)
	{
		if (!bStand) { return; }
		const FVector Forward = Ship->GetActorQuat().RotateVector(Facing.GetSafeNormal2D());
		Walker->PlaceOnFloor(Planet, Ship->FromShipM(FVector(X,Y,.02)), Forward);
		Walker->StandUpAboard(Forward);
		if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = bShowHud; }
	};
	ASpaceCharacter::FCommands Walk;
	const auto Aim = [this, &Walk](const FVector& WorldCm)
	{
		const FQuat Home = Ship->GetActorQuat();
		const FVector Now = Home.UnrotateVector(Walker->LookDirection());
		const FVector Want = Home.UnrotateVector(WorldCm - Walker->InteractionHeadCm()).GetSafeNormal();
		Walk.YawRad = FMath::FindDeltaAngleRadians(FMath::Atan2(Now.Y,Now.X), FMath::Atan2(Want.Y,Want.X));
		Walk.PitchRad = FMath::Asin(FMath::Clamp(Want.Z,-1.,1.)) - FMath::Asin(FMath::Clamp(Now.Z,-1.,1.));
	};
	const auto Point = [this, &Aim](const double X, const double Y, const double Z)
	{
		Aim(Ship->FromShipM(FVector(X,Y,Z)));
	};
	const auto ScreenButton = [&Aim](const USpaceDiegeticScreenComponent* Screen, const TCHAR* Name)
	{
		for (const FSpaceScreenButton& Key : Screen->Buttons())
		{
			if (Key.Id != Name) { continue; }
			const FVector2D UV = Key.RectUV.GetCenter();
			const FVector2D Size = Screen->PhysicalSizeCm();
			Aim(Screen->GetComponentTransform().TransformPosition(FVector(0., (.5-UV.X)*Size.X, (.5-UV.Y)*Size.Y)));
			return;
		}
	};
	const auto Button = [Cabin, &ScreenButton](const bool bEngineering, const TCHAR* Name)
	{
		ScreenButton(Cabin->Reader(bEngineering),Name);
	};
	const double T = Run.Timer;
	const FVector Here = Ship->ToShipM(Walker->GetActorLocation());
	const double FeetM = Here.Z - Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()*.01;
	const auto Press = [this, &Run, T, &Walk](const TCHAR* Expected)
	{
		if (Run.ClickedSec >= 0. || T < .52 || FScreenshotRequest::IsScreenshotRequested()) { return; }
		const FString Prompt = Walker->FocusPrompt();
		const bool bMatched = Prompt.Contains(Expected);
		if (!bMatched && T < 2.) { return; }
		Run.Check(bMatched, FString::Printf(TEXT("F at %s, prompt '%s'"), Expected, *Prompt));
		Walk.bUse = bMatched;
		Run.ClickedSec = T;
	};
	const auto After = [&Run, T](const double Delay)
	{
		return Run.ClickedSec > 0. && T > Run.ClickedSec + Delay;
	};
	const auto Sample = [this, &Run, T, DeltaSeconds, &Here, FeetM, Cabin](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture) + TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("phase"), TestPhase);
		Data->SetNumberField(TEXT("time_s"), T);
		Data->SetNumberField(TEXT("frame_ms"), DeltaSeconds*1000.);
		Data->SetNumberField(TEXT("x_m"), Here.X);
		Data->SetNumberField(TEXT("y_m"), Here.Y);
		Data->SetNumberField(TEXT("feet_m"), FeetM);
		Data->SetBoolField(TEXT("aboard"), Walker->IsAboard());
		Data->SetNumberField(TEXT("kg"), Cabin->FreightKg());
		Data->SetNumberField(TEXT("cases"), Cabin->CasesLoaded());
		Data->SetNumberField(TEXT("deck_fixtures"), Cabin->FixtureCount());
		Data->SetBoolField(TEXT("berth_shadows"), Cabin->HasBerthShadows());
		FApronCheck(*Ship,*Outpost).Record(*Data);
		Data->SetStringField(TEXT("floor_actor"),GetNameSafe(Walker->GetCharacterMovement()->CurrentFloor.HitResult.GetActor()));
		Data->SetStringField(TEXT("floor_component"),GetNameSafe(Walker->GetCharacterMovement()->CurrentFloor.HitResult.GetComponent()));
		Data->SetNumberField(TEXT("ramp"), Ship->RampState());
		Data->SetNumberField(TEXT("desk"), Cabin->DeskFraction());
		Data->SetNumberField(TEXT("shutter"), Cabin->ShadeFraction());
		Data->SetBoolField(TEXT("reading_light"), Cabin->IsReading());
		if (const auto* Bedside = Cabin->Bedside())
		{
			Data->SetStringField(TEXT("climate"),Bedside->HoveredButtonId());
			Data->SetNumberField(TEXT("drawer"),Cabin->MovingDrawer());
			Data->SetNumberField(TEXT("extension"),Cabin->DrawerFraction());
		}
		Data->SetStringField(TEXT("focus"), Walker->FocusPrompt());
		Data->SetStringField(TEXT("freight"), Cabin->Reader(false)->HoveredButtonId());
		Data->SetStringField(TEXT("engineering"), Cabin->Reader(true)->HoveredButtonId());
		Data->SetBoolField(TEXT("menu"), MenuStack.IsOpen());
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory / File, false, false);
			Data->SetStringField(TEXT("image"), File);
			Run.Images.Add(File);
			UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] %s pos=(%.2f %.2f) feet=%.3fm, %d cases, '%s'"),
				*File, Here.X, Here.Y, FeetM, Cabin->CasesLoaded(), *Walker->FocusPrompt());
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
		Run.NextSample = T+.125;
	};
	if (T >= Run.NextSample) { Sample(); }

	// A single low reading after crossing a blocker would miss stepping
	// onto a resident lodged under the deck. Inspect every movement tick.
	if ((TestPhase == 8 || TestPhase == 16) && T > .28 && !bStand && FMath::Abs(FeetM) > Run.PeakCabinHeightM)
	{
		Run.PeakCabinHeightM = FMath::Abs(FeetM);
		const FHitResult& Floor = Walker->GetCharacterMovement()->CurrentFloor.HitResult;
		Run.CabinFloor = FString::Printf(TEXT("%s.%s at %s"), *GetNameSafe(Floor.GetActor()),
			*GetNameSafe(Floor.GetComponent()), *Here.ToString());
	}

	switch (TestPhase)
	{
	case 1:
		Stand(-6.33,.0,FVector::ForwardVector);
		Point(-2.3,.01,1.13);
		if (T > 1.2) { Sample(TEXT("01_arrival")); }
		if (T > 1.55)
		{
			Run.Check(Walker->IsAboard() && FMath::Abs(FeetM) < .14 && Cabin->CasesLoaded() == 0,
				FString::Printf(TEXT("aboard an empty hold at deck +%.3fm"), FeetM));
			FApronCheck(*Ship,*Outpost).Check(Run);
			Next();
		}
		break;
	case 2:
		Stand(-4.19,.15,FVector(0.,-1.,0.),true);
		Button(false,TEXT("PACK / HOLD"));
		if (T > .70) { Sample(TEXT("02_freight_empty")); }
		if (T > .95) { Press(TEXT("PACK / HOLD")); }
		if (After(.46))
		{
			Run.Check(MenuStack.IsOpen() && MenuStack.Page().bTwoPane && Cabin->Reader(false)->HasLeasedRenderTarget(),
				TEXT("reader opens real pack / hold transfer"));
			Next();
		}
		break;
	case 3:
		if (T > .28) { Sample(TEXT("03_transfer")); }
		if (T > .61)
		{
			const bool bFound = MenuStack.IsOpen() && MenuStack.Find(TEXT("Ration pack"));
			if (bFound) { MenuStack.Pick(); }
			MenuStack.Close();
			Run.Check(bFound && Economy.Hold().Count(TEXT("ration")) == 1 && PlayerPack.Count(TEXT("ration")) == 1,
				TEXT("one ration changed hands, one remained in pack"));
			Next();
		}
		break;
	case 4:
		Stand(-3.49,.428,FVector(0.,-1.,0.));
		Point(-3.38,-.693,.93);
		if (TestNote == 0 && T > .56)
		{
			Run.Check(Cabin->CasesLoaded() == 1 && FMath::Abs(Cabin->FreightKg()-.4) < .001,
				TEXT("one soft pack appeared for 400 g of provisions"));
			const int32 Quantity = FMath::Max(3, Economy.HoldRoom());
			Economy.Load(ESpaceGood::Machinery, Quantity/3);
			Economy.Load(ESpaceGood::Water, Quantity/3);
			Economy.Load(ESpaceGood::Luxuries, Quantity-2*(Quantity/3));
			TestNote = 1;
		}
		if (T > 1.24) { Press(TEXT("Inspect case")); }
		if (After(.35)) { Sample(TEXT("04_bay_loaded")); }
		if (After(.65))
		{
			Run.Check(Cabin->CasesLoaded() == 6 && FMath::Abs(Cabin->FreightKg()-Economy.Hold().MassKg()) < .01,
				FString::Printf(TEXT("%d transfer cases for %.1f kg"), Cabin->CasesLoaded(), Cabin->FreightKg()));
			Next();
		}
		break;
	case 5:
		Stand(-4.22,.099,FVector(0.,-1.,0.));
		// The scanner follows the selected physical case. The supplies
		// case on the top shelf corresponds to row four, on page two.
		if (TestNote == 0)
		{
			const auto& Buttons = Cabin->Reader(false)->Buttons();
			if (Run.ClickedSec >= 0. || Buttons.ContainsByPredicate([](const FSpaceScreenButton& Key)
				{ return Key.bEnabled && Key.Id == TEXT("PREV"); }))
			{
				if (Run.ClickedSec < 0.) { Button(false,TEXT("PREV")); }
				Press(TEXT("PREV"));
				if (After(.38))
				{
					Run.Check(Buttons.ContainsByPredicate([](const FSpaceScreenButton& Key)
						{ return Key.Id == TEXT("LOAD 01"); }), TEXT("returned to first manifest page"));
					TestNote = 1;
					Run.ClickedSec = -1.;
					Run.Timer = Run.NextSample = 0.;
				}
				break;
			}
			TestNote = 1;
		}
		if (Run.ClickedSec < 0.) { Button(false,TEXT("LOAD 01")); }
		Press(TEXT("LOAD 01"));
		if (After(.57)) { Sample(TEXT("05_manifest")); }
		if (After(.79)) { Next(); }
		break;
	case 6:
		Button(false,TEXT("NEXT"));
		Press(TEXT("NEXT"));
		if (After(.56)) { Sample(TEXT("06_manifest_next")); }
		if (After(.8))
		{
			const auto& Buttons = Cabin->Reader(false)->Buttons();
			Run.Check(Buttons.ContainsByPredicate([](const FSpaceScreenButton& Key)
				{ return Key.bActive && Key.Id == TEXT("LOAD 04"); }), TEXT("second manifest page reached by panel click"));
			Next();
		}
		break;
	case 7:
		Stand(-2.67,.339,FVector(0.,-1.,0.));
		Point(-2.492,-1.,1.602);
		Press(TEXT("Raise cargo ramp"));
		if (After(.44)) { Sample(TEXT("07_ramp_handle")); }
		if (After(.7))
		{
			Run.Check(!Ship->IsRampGoingOpen(), TEXT("physical handle requests safe ramp closure"));
			Next();
		}
		break;
	case 8:
		Stand(-4.39,.01,FVector::ForwardVector);
		Walk.Forward = T > .4 && Here.X <= .25 ? 1. : 0.;
		Walk.bWalk = true;
		if (Here.X > -2.19 || T > 6.5) { Sample(TEXT("08_port_aisle")); }
		if ((Here.X > .25 && Ship->IsRampShut()) || T > 9.)
		{
			Run.Check(Here.X > .25 && FMath::Abs(FeetM) < .12 && Walker->IsAboard() && Ship->IsRampShut(),
				FString::Printf(TEXT("walk through hold bulkhead x=%.2f, feet=%.3f, ramp=%.2f"), Here.X,FeetM,Ship->RampState()));
			Walk.Forward = 0.;
			Next();
		}
		break;
	case 9:
		Stand(.527,-.071,FVector::RightVector);
		if (Run.ClickedSec < 0.) { Button(true,TEXT("DIAGNOSTICS")); }
		Press(TEXT("DIAGNOSTICS"));
		if (After(.6)) { Sample(TEXT("09_systems")); }
		if (After(.9))
		{
			Run.Check(Cabin->Reader(true)->Buttons().ContainsByPredicate([](const FSpaceScreenButton& Key)
				{ return Key.Id == TEXT("SHOW LOCATION"); }), TEXT("engineering reader reports current bay channels"));
			Next();
		}
		break;
	case 10:
		Stand(.58,-.29,FVector::RightVector);
		Point(.57,1.,.978);
		Press(TEXT("Lower workbench"));
		if (After(.79)) { Sample(TEXT("10_worktop")); }
		if (After(1.02))
		{
			Run.Check(Cabin->DeskFraction() > .99 && Walker->FocusPrompt().Contains(TEXT("Exchange tools")),
				TEXT("desk reaches horizontal and exposes tool board"));
			Next();
		}
		break;
	case 11:
		Stand(2.535,-.525,FVector::RightVector);
		Point(2.56,1.27,1.22);
		if (T > .79) { Sample(TEXT("11_berth")); }
		if (T > 1.15) { Next(); }
		break;
	case 12:
		Stand(3.243,-.112,FVector::RightVector);
		Point(3.507,.931,1.48);
		Press(TEXT("Switch off reading"));
		if (After(.41))
		{
			Run.Check(!Cabin->IsReading(), TEXT("reading light switched off by hand"));
			Next();
		}
		break;
	case 13:
		Point(3.507,.931,1.286);
		Press(TEXT("Close berth"));
		if (After(1.53))
		{
			Run.Check(Cabin->ShadeFraction() < .001, TEXT("four shutter leaves seated"));
			Next();
		}
		break;
	case 14:
		Stand(2.556,-.532,FVector::RightVector);
		Point(2.55,1.14,1.12);
		if (T > .77) { Sample(TEXT("12_privacy")); }
		if (T > 1.07) { Press(TEXT("Open berth")); }
		if (After(1.58))
		{
			Run.Check(Cabin->ShadeFraction() > .999, TEXT("reopened by aiming at shutter"));
			Ship->SetPowerPlantOnline(false);
			Next();
		}
		break;
	case 15:
		if (T > .35)
		{
			const bool bOff = !Cabin->Reader(false)->IsPowered() && !Cabin->Reader(true)->IsPowered()
				&& (!Cabin->Bedside() || !Cabin->Bedside()->IsPowered());
			Run.Check(bOff && !Cabin->Reader(false)->ClickAtUV(FVector2D(.19,.91)), TEXT("unpowered readers reject input"));
			Ship->SetPowerPlantOnline(true);
			Next();
		}
		break;
	case 16:
		Stand(-.324,.001,FVector::ForwardVector);
		Walk.bWalk = true;
		Walk.Forward = T > .85 ? 1. : 0.;
		if (T > .56) { Sample(TEXT("13_habitat")); }
		if (Here.X > 5.1 || T > 8.)
		{
			Run.Check(Here.X > 5.1 && FMath::Abs(FeetM) < .12 && Walker->IsAboard() && Cabin->DeskFraction() > .99,
				FString::Printf(TEXT("clear path past open workbench and berth to flight deck x=%.2f feet=%.3f"), Here.X,FeetM));
			Run.Check(Run.PeakCabinHeightM < .12 && !Run.CabinFloor.IsEmpty(),
				FString::Printf(TEXT("full walk peak %.3fm, %s"),Run.PeakCabinHeightM,*Run.CabinFloor));
			FApronCheck(*Ship,*Outpost).Check(Run);
			Walk.Forward = 0.;
			if (Run.bCheckHab) { Next(); }
			else { Run.Next(*Camera); }
		}
		break;
	case 17:
		Stand(1.444,.194,FVector(.53,.848,0.));
		ScreenButton(Cabin->Bedside(),TEXT("READING"));
		Press(TEXT("READING"));
		if (After(.71)) { Sample(TEXT("14_climate")); }
		if (After(1.1))
		{
			Run.Check(Cabin->Bedside()->HasLeasedRenderTarget() && Cabin->Bedside()->IsPowered() && Cabin->IsReading(),
				TEXT("live bedside weather page switched reading light back on"));
			Next();
		}
		break;
	case 18:
	case 19:
	case 20:
	{
		// Inspect the actual material folds, retention clips and small tools
		// after using the lights, without making the pilot stand in the berth.
		Stand(3.812,-.391,FVector::RightVector);
		const double U = FMath::SmoothStep(0.,3.7,T);
		const int32 View = TestPhase-18;
		const FVector From[] = {{3.107-.682*U,.114+.118*U,1.421-.213*U},
			{2.423-.182*U,.83,1.397},{.315+.533*U,.104,1.204-.091*U}};
		const FVector AimAt[] = {{2.566,1.396,.912},{2.214,1.547,.748},{.573,1.124,.93}};
		const float Lens[] = {64.f,49.f,56.f};
		const TCHAR* Pictures[] = {TEXT("15_linen"),TEXT("16_jacket"),TEXT("17_workshop")};
		if (PC->GetViewTarget()!=Camera)
		{
			Camera->AttachToActor(Ship,FAttachmentTransformRules::KeepWorldTransform);
			PC->SetViewTarget(Camera);
		}
		Camera->SetActorRelativeLocation(From[View]*100.);
		Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(AimAt[View]-From[View],FVector::UpVector).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Lens[View]);
		if (T>2.1) { Sample(Pictures[View]); }
		if (T>4.1)
		{
			if (TestPhase==20)
			{
				Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
				PC->SetViewTarget(Walker);
			}
			Next();
		}
		break;
	}
	case 21:
	case 22:
	case 23:
	{
		const bool bGuard = TestPhase==23;
		const int32 Slot = TestPhase==21 ? 0 : 1;
		const double X = Slot==0 ? 2.03 : 3.07;
		Stand(X,bGuard ? .468 : -.058,FVector::RightVector);
		Point(X,.91,.183);
		if (T>.91) { Press(Slot==0 ? TEXT("Open kit drawer") : TEXT("Open stores")); }
		if (After(.287))
		{
			Sample(bGuard ? TEXT("20_blocked") : Slot==0 ? TEXT("18_kit") : TEXT("19_stores"));
		}
		if (After(.83) && TestNote==0)
		{
			const bool bOpen = Cabin->MovingDrawer()==Slot && Cabin->DrawerFraction()>.999
				&& MenuStack.IsOpen() && MenuStack.Page().bTwoPane;
			const bool bClosed = Cabin->MovingDrawer()==INDEX_NONE && !MenuStack.IsOpen();
			Run.Check(bGuard ? bClosed : bOpen,FString::Printf(TEXT("drawer %d: travel %.2f, menu %d, obstructed %d"),
				Slot,Cabin->DrawerFraction(),MenuStack.IsOpen(),bGuard));
			if (MenuStack.IsOpen()) { MenuStack.Close(); }
			TestNote = 1;
		}
		if (After(1.61))
		{
			Run.Check(Cabin->MovingDrawer()==INDEX_NONE && Cabin->DrawerFraction()<.001,
				TEXT("stowage safely latched after exchange"));
			Next();
		}
		break;
	}
	case 24:
		Stand(1.42,.112,FVector(.53,.848,0.));
		ScreenButton(Cabin->Bedside(),TEXT("PRIVACY"));
		Press(TEXT("PRIVACY"));
		if (After(.82)) { Sample(TEXT("21_shutter")); }
		if (After(1.63))
		{
			Run.Check(Cabin->ShadeFraction()<.001,TEXT("privacy leaves fully seated from the weather station"));
			Run.Next(*Camera);
		}
		break;
	default:
		Run.Check(false,TEXT("unexpected cabin phase"));
		Run.Next(*Camera);
		break;
	}
	Walker->Script = Walk;
}

// From a dockside exchange to a powered turn without teleporting the pilot.
// Keep the platform, the visual effects, the NPC and the camera live during
// boarding. A bad step or a missing use prompt must show up in the recording.
void ASpaceGameMode::TickRaiderDeckTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds, TEXT("raider-deck"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")) || ASpaceNpc::AreNpcsDisabled())
		{
			Run.Check(false, TEXT("pad, V7 ship and NPCs enabled"));
			Run.Next(*Camera);
			return;
		}
		const ASpaceShip::FPad& Pad = Outpost->Pads()[0];
		if (Ship->Class().Id != TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet, Pad);
		Ship->SnapParts(1., 1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin, 1);
		Ship->Script = ASpaceShip::FCommands();
		Run.FieldCm = Pad.CentreCm;
		Run.Vertical = Pad.Up;
		Run.Ahead = Ship->GetActorForwardVector();
		Run.Across = Ship->GetActorRightVector();
		const double Toe = Ship->RampFootM().X;
		Walker->SetShip(Ship);
		Walker->PlaceOnFloor(Planet, Run.At(Toe-1.64,0.,.01), Run.Ahead);
		Walker->SetFirstPerson(false);
		PC->SetViewTarget(Walker);
		Run.SavedPack = PlayerPack;
		Run.SavedHold = Economy.Hold();
		Run.bStoresSaved = true;
		Economy.Hold().Clear();
		Economy.Load(ESpaceGood::Water, FMath::Max(1, Economy.HoldRoom()/3));
		Economy.Load(ESpaceGood::Machinery, FMath::Max(1, Economy.HoldRoom()/2));

		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const FVector Shoe = Run.At(Toe+.54,-1.84,.01);
		ASpaceNpc* Worker = GetWorld()->SpawnActor<ASpaceNpc>(Shoe, FRotator::ZeroRotator, Params);
		Run.Mechanic = Worker;
		if (!Worker)
		{
			Run.Check(false, TEXT("placed mechanic at the port side of the ramp"));
			Run.Next(*Camera);
			return;
		}
		Worker->Stand(TEXT("mechanic"), 9438u, Shoe, Run.Across-Run.Ahead, Pad.Up, Outpost->PlaceIndex());
		Worker->SetAppearanceDetail(205.);
		Worker->RespondToPlayer(TEXT("All four lift collars read clean. Last case is strapped in."),
			ESpaceConversationMood::Neutral, true);
		Next();
		return;
	}

	const FSpaceWyvernCabin* Cabin = Ship->CabinEquipment();
	const FSpaceWyvernLift* Lift = Ship->LiftEquipment();
	ASpaceNpc* Worker = Run.Mechanic.Get();
	if (!Cabin || !Lift || !Worker)
	{
		Run.Check(false, TEXT("Wyvern cabin, four lift drives and deck mechanic live"));
		Run.Next(*Camera);
		return;
	}
	const FVector UpInShip = Ship->GetActorQuat().UnrotateVector(Planet->UpAt(Ship->GetActorLocation()));
	Run.BankDeg = FMath::RadiansToDegrees(FMath::Atan2(UpInShip.Y, UpInShip.Z));
	const FVector Human = Ship->ToShipM(Walker->GetActorLocation());
	const double ShoeZ = Human.Z - Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * .01;
	const double DeckM = FVector::DotProduct(Ship->GetActorLocation()-Run.FieldCm,Run.Vertical) * .01;
	const double T = Run.Timer;
	const auto Record = [this, &Run, Cabin, Lift, Worker, Human, ShoeZ, DeckM, DeltaSeconds, T](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture) + TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Point = MakeShared<FJsonObject>();
		Point->SetNumberField(TEXT("phase"), TestPhase);
		Point->SetNumberField(TEXT("time_s"), T);
		Point->SetNumberField(TEXT("frame_ms"), 1000.*DeltaSeconds);
		Point->SetNumberField(TEXT("above_pad_m"), DeckM);
		Point->SetNumberField(TEXT("ground_m"), Ship->AltitudeM());
		Point->SetNumberField(TEXT("speed_mps"), Ship->SpeedMps());
		Point->SetNumberField(TEXT("bank_deg"), Run.BankDeg);
		Point->SetNumberField(TEXT("gear"), Ship->GearState());
		Point->SetNumberField(TEXT("ramp"), Ship->RampState());
		Point->SetNumberField(TEXT("lift_doors"), Lift->Aperture());
		Point->SetNumberField(TEXT("lift_thrust"), Lift->Thrust());
		Point->SetNumberField(TEXT("lift_lm"), Lift->BayLumens());
		Point->SetBoolField(TEXT("interlocks"), Lift->HasInterlocks());
		Point->SetNumberField(TEXT("limit_mps"), Ship->TopSpeedMps());
		Point->SetNumberField(TEXT("wing"), Ship->Handling().Wing);
		Point->SetNumberField(TEXT("boost"), Ship->Handling().Boost);
		Point->SetNumberField(TEXT("wash"), Lift->Wash());
		Point->SetNumberField(TEXT("trail"), Lift->Vapour());
		Point->SetNumberField(TEXT("puffs"), Lift->Cards());
		Point->SetNumberField(TEXT("jets"), Lift->JetsDrawn());
		Point->SetBoolField(TEXT("helm_light"), Cabin->PanelIsLit());
		Point->SetBoolField(TEXT("ramp_light"), Cabin->RampIsLit());
		Point->SetBoolField(TEXT("crew_talking"), Worker->InDialogue());
		Point->SetNumberField(TEXT("crew_height_cm"), FVector::DotProduct(Worker->Feet()-Run.FieldCm,Run.Vertical));
		if (Picture && TestPhase<=9)
		{
			TArray<TSharedPtr<FJsonValue>> Residents;
			int32 Under = 0;
			for (TActorIterator<ASpaceNpc> It(GetWorld()); It; ++It)
			{
				if (It->IsHidden()) { continue; }
				const FVector Offset = It->Feet()-Run.FieldCm;
				if (Offset.SizeSquared()>FMath::Square(1950.) ||
					FMath::Abs(FVector::DotProduct(Offset,Run.Vertical))>47.) { continue; }
				const planet::Vec3d At{FVector::DotProduct(Offset,Run.Ahead)*.01,FVector::DotProduct(Offset,Run.Across)*.01,0.};
				const bool bCovered = !wyvern::preflight::ClearLine(At,At);
				Under += bCovered ? 1 : 0;
				auto Person = MakeShared<FJsonObject>();
				Person->SetStringField(TEXT("resident"),It->Name());
				Person->SetStringField(TEXT("role"),It->Trade());
				Person->SetStringField(TEXT("activity"),It->Doing());
				Person->SetBoolField(TEXT("site"),It->BelongsTo()==Outpost);
				Person->SetBoolField(TEXT("covered"),bCovered);
				Person->SetNumberField(TEXT("pad_x_m"),At.x);
				Person->SetNumberField(TEXT("pad_y_m"),At.y);
				Residents.Add(MakeShared<FJsonValueObject>(Person));
			}
			Point->SetArrayField(TEXT("apron"),Residents);
			Point->SetNumberField(TEXT("under_hull"),Under);
		}
		Point->SetNumberField(TEXT("walk_x_m"), Human.X);
		Point->SetNumberField(TEXT("walk_y_m"), Human.Y);
		Point->SetNumberField(TEXT("foot_z_m"), ShoeZ);
		Point->SetBoolField(TEXT("aboard"), Walker->IsAboard());
		Point->SetBoolField(TEXT("piloting"), Ship->HasPilot());
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory / File, false, false);
			Point->SetStringField(TEXT("image"), File);
			Run.Images.Add(File);
			UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] %s  %.1fm / %.1fm/s  doors %.2f thrust %.2f wash %.2f trail %.2f, %d puffs"),
				Picture, DeckM, Ship->SpeedMps(), Lift->Aperture(), Lift->Thrust(), Lift->Wash(), Lift->Vapour(), Lift->Cards());
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Point));
		Run.NextSample = T + .05;
	};
	const auto SetView = [this, PC](AActor* Target, bool bShowHUD)
	{
		if (Target != Camera) { Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform); }
		if (PC->GetViewTarget() != Target) { PC->SetViewTarget(Target); }
		if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = bShowHUD; }
	};
	const auto Cinema = [this, &SetView](const FVector& EyeM, const FVector& AtM, const float Fov)
	{
		SetView(Camera, false);
		if (Camera->GetAttachParentActor() != Ship)
		{
			Camera->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
		}
		Camera->SetActorRelativeLocation(EyeM*100.);
		Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(AtM-EyeM, FVector::UpVector).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Fov);
	};
	if (T >= Run.NextSample) { Record(); }
	if (TestPhase <= 8) { Run.bDoorSafe &= Lift->Thrust() < .003; }
	else
	{
		Run.StrongestWash = FMath::Max(Run.StrongestWash, Lift->Wash());
		Run.StrongestTrail = FMath::Max(Run.StrongestTrail, Lift->Vapour());
		if (Lift->Wash() > .03) { Run.PeakGroundPuffs = FMath::Max(Run.PeakGroundPuffs, Lift->Cards()); }
		if (Lift->Vapour() > .08 && DeckM > 45.) { Run.PeakTrailPuffs = FMath::Max(Run.PeakTrailPuffs, Lift->Cards()); }
	}
	ASpaceCharacter::FCommands Walk;
	ASpaceShip::FCommands Input;
	switch (TestPhase)
	{
	case 1:
		Cinema(FVector(-24.2,16.35,3.94), FVector(-2.85,.22,1.14), 61.f);
		if (T > 2.1) { Record(TEXT("01_shift_change")); }
		if (T > 2.55)
		{
			Run.Check(Cabin->RampIsLit() && Ship->IsRampOpen() && !Ship->IsAnyoneOnRamp(),
				TEXT("clear ramp with the loading lamp on"));
			Run.Check(Worker->IsUpright() && Worker->HasAppearance() && Worker->BodyMesh() && Worker->CanConverse(),
				TEXT("mechanic can talk with player"));
			Worker->RespondToPlayer(TEXT("Keep her level until you clear the tower. Good flying out there."),
				ESpaceConversationMood::Cheerful, true);
			Next();
		}
		break;
	case 2:
		// Look along the ramp rail. Leave room for the pilot's speaking
		// animation without the back of their head obscuring the deckhand.
		Cinema(FVector(-13.41,-.95,.369), FVector(-10.78,-1.396,-.038), 44.f);
		if (T > .94) { Record(TEXT("02_clearance")); }
		if (T > 1.51)
		{
			const double FootCm = FVector::DotProduct(Worker->Feet()-Run.FieldCm,Run.Vertical);
			Run.Check(Worker->InDialogue() && FMath::Abs(FootCm)<6.,
				FString::Printf(TEXT("deckhand speaking with feet %.1f cm above pad"), FootCm));
			Next();
		}
		break;
	case 3:
		Cinema(FVector(-15.93,-2.136,.432), FVector(-7.81,.02,.49), 60.f);
		Walk.Forward = 1.;
		Walk.bWalk = true;
		if (Human.X > -10.12 || T > 4.1) { Record(TEXT("03_ramp")); }
		if (Human.X > -7.25 || T > 7.)
		{
			Run.Check(Human.X > -7.42 && ShoeZ > -.62 && FMath::Abs(Human.Y) < .6,
				FString::Printf(TEXT("climbed the ramp to x %.2f with feet z %.2f"), Human.X, ShoeZ));
			Worker->EndDialogue();
			Worker->March(Run.At(-14.3,-19.,.01));
			Walker->SetFirstPerson(true);
			Next();
		}
		break;
	case 4:
		SetView(Walker, false);
		Walk.bWalk = true;
		Walk.Forward = 1.;
		if (Human.X > -5.6 || T > 2.7) { Record(TEXT("04_load_bay")); }
		if (Human.X > Ship->StandBySeatM().X-.22 || Walker->FocusPrompt().Contains(TEXT("Fly the ship")) || T > 15.)
		{
			Walk.Forward = 0.;
			const bool bReady = Walker->IsAboard() && Ship->IsBySeat(Walker->GetActorLocation());
			Run.Check(bReady && FMath::Abs(ShoeZ)<.15,
				FString::Printf(TEXT("walked from pad to seat at x %.2f, y %.2f feet z %.2f"), Human.X, Human.Y, ShoeZ));
			if (bReady) { Walk.bUse = true; }
			Next();
		}
		break;
	case 5:
		if (!Ship->HasPilot())
		{
			if (T < 1.25) { break; }
			// Continue capturing lift behaviour after reporting a boarding
			// failure. Never turn a failed physical walk into a passing test.
			Run.Check(false, TEXT("use at the seat gave the walker control"));
			Ship->SeatPilot(Walker);
		}
		SetView(Ship, false);
		if (T > 3.85 && !Ship->IsSeatTransitioning()) { Record(TEXT("05_powered_helm")); }
		if ((T > 4.43 && !Ship->IsSeatTransitioning()) || T > 7.5)
		{
			Run.Check(Cabin->PanelIsLit() && Ship->HasPilot() && Walker->IsSeatedInShip(), TEXT("illuminated flight deck, pilot seated"));
			Input.bRamp = true;
			Next();
		}
		break;
	case 6:
		Cinema(FVector(-15.81,4.23,.79), FVector(-7.52,.1,.63), 49.f);
		if (T > 3.2) { Record(TEXT("06_closing")); }
		if (T > 3.8)
		{
			Run.Check(Ship->RampState()>.05 && Ship->RampState()<.95 && !Ship->IsRampGoingOpen(), TEXT("motor closing ramp"));
			Next();
		}
		break;
	case 7:
		Cinema(FVector(-.24,-6.29,-1.03), FVector(1.035,-4.062,.327), 53.f);
		if (T > 1.03) { Record(TEXT("07_armoured")); }
		if (T > 1.49)
		{
			Run.Check(Lift->Aperture() < .01 && Ship->IsLanded(), TEXT("heat shields cover the lift wells during loading"));
			Next();
		}
		break;
	case 8:
		Cinema(FVector(-.24,-6.29,-1.03), FVector(1.035,-4.062,.327), 53.f);
		if (Lift->Aperture() > .995 || T > 6.)
		{
			if (Run.ClickedSec < 0.) { Run.ClickedSec = T; }
			if (T-Run.ClickedSec > .66) { Record(TEXT("08_lift_ready")); }
			if (T-Run.ClickedSec > 1.07)
			{
				Run.Check(Run.bDoorSafe && Ship->IsRampShut() && Lift->Aperture() > .995 && !Cabin->RampIsLit(),
					TEXT("ramp secure, loading lamp off, four exposed drives idle"));
				Run.Check(Lift->HasInterlocks() && (Lift->BayLumens()>500.f || FSpaceWyvernWorkLight::Gain()<=0.f),
					FString::Printf(TEXT("interlock strips active, %.0f lumen idle bell"),Lift->BayLumens()));
				Next();
			}
		}
		break;
	case 9:
		Cinema(FVector(-12.54,14.44,-.872), FVector(-2.21,3.51,-.719), 62.f);
		Input.Up = 1.;
		if (T > .68) { Record(TEXT("09_wash")); }
		if (T > 1.32)
		{
			Run.Check(!Ship->IsLanded() && Lift->Thrust() > .15, TEXT("lift drives burning on vertical departure"));
			Next();
		}
		break;
	case 10:
		Cinema(FVector(-13.68,-9.32,-3.81), FVector(-5.9,-3.38,.48), 62.f);
		Input.Up = 1.;
		if (T > 1.24) { Input.Forward = .52; }
		if (T > 1.52) { Record(TEXT("10_vectoring")); }
		if (T > 2.78)
		{
			const bool bDry = FParse::Param(FCommandLine::Get(), TEXT("NoWyvernMist"));
			Run.Check(bDry ? Run.PeakGroundPuffs==0 : Run.StrongestWash>.04 && Run.PeakGroundPuffs>0,
				FString::Printf(TEXT("peak wash %.3f with %d puffs"), Run.StrongestWash, Run.PeakGroundPuffs));
			Ship->SetThirdPersonCamera(true);
			Next();
		}
		break;
	case 11:
		SetView(Ship, true);
		Input.Forward = 1.;
		// Climb into clear air before levelling off. At just 215 m the
		// proximity governor limits a laden courier to about 105 m/s.
		Input.Up = (DeckM < 240. || Ship->TopSpeedMps()<171.) && DeckM<625. ? .68 : 0.;
		if (TestNote == 0 && DeckM > 32.)
		{
			Input.bGear = Ship->IsGearDown();
			TestNote = 1;
		}
		if ((T > 3.25 && Ship->SpeedMps() > 138.) || T > 13.) { Record(TEXT("11_departing")); }
		if ((T > 3.89 && Ship->SpeedMps() > 155.) || T > 13.67)
		{
			Run.Check(DeckM > 100. && Ship->SpeedMps() > 110. && Ship->Handling().Wing > .8,
				FString::Printf(TEXT("clear of the field at wing speed, %.1fm above pad, %.1f/%.1fm/s, wing %.3f"),
					DeckM, Ship->SpeedMps(), Ship->TopSpeedMps(), Ship->Handling().Wing));
			Next();
		}
		break;
	case 12:
		SetView(Ship, true);
		Input.Forward = .91;
		Input.bBurn = T>.61 && T<1.93;
		Input.RollRad = T < 1.06 ? .812*DeltaSeconds : 0.;
		if (T > 1.74) { Record(TEXT("12_climbing_turn")); }
		if (T > 2.31)
		{
			Run.Check(FMath::Abs(Run.BankDeg) > 28., FString::Printf(TEXT("sustained %.1f deg bank"), Run.BankDeg));
			Next();
		}
		break;
	case 13:
		Cinema(FVector(-17.,-11.81,3.81), FVector(-3.15,-6.83,1.26), 60.f);
		Input.Forward = .83;
		if (T > 1.07) { Record(TEXT("13_tip_vortices")); }
		if (T > 1.58)
		{
			const bool bDry = FParse::Param(FCommandLine::Get(), TEXT("NoWyvernMist"));
			Run.Check(bDry ? Run.PeakTrailPuffs==0 : Run.StrongestTrail>.08 && Run.PeakTrailPuffs>0,
				FString::Printf(TEXT("wingtip condensation %.3f with %d puffs"), Run.StrongestTrail, Run.PeakTrailPuffs));
			Run.FastestLeaderMps = Ship->SpeedMps();
			Next();
		}
		break;
	default:
		Cinema(FVector(10.17,-10.78,-6.4), FVector(-.05,-2.86,.35), 61.f);
		Input.bBrake = true;
		if (T > .93) { Record(TEXT("14_air_brake")); }
		if (T > 1.21)
		{
			Run.Check(Ship->SpeedMps() < Run.FastestLeaderMps-8. && Lift->Thrust()>.15 && Lift->Aperture()>.96,
				TEXT("braking redeploys the lift drives"));
			Run.Next(*Camera);
		}
		break;
	}
	Walker->Script = Walk;
	Ship->Script = Input;
}

// Unlike the short boarding sequence, this waits for a real resident at
// work in Valehaven. A missing or disconnected mechanic fails the run.
void ASpaceGameMode::TickRaiderFitterTest(const float DeltaSeconds)
{
	using Fitter = FSpaceWyvernFitter;
	using Step = Fitter::EStep;
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this,&Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.ClickedSec=-1.;
		Run.Timer=Run.NextSample=.0;
	};
	if (TestPhase==0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-fitter"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")) || ASpaceNpc::AreNpcsDisabled())
		{
			Run.Check(false,TEXT("pad, V7 ship and residents enabled"));
			Run.Next(*Camera);
			return;
		}
		const auto& Pad=Outpost->Pads().Last();
		if (Ship->Class().Id != TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet,Pad);
		Ship->SnapParts(1.,1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin,1);
		Ship->Script=ASpaceShip::FCommands();
		Run.FieldCm=Pad.CentreCm;
		Run.Vertical=Pad.Up;
		Run.Ahead=Ship->GetActorForwardVector();
		Run.Across=Ship->GetActorRightVector();
		Walker->SetShip(Ship);
		Walker->SetFirstPerson(true);
		Walker->PlaceOnFloor(Planet, Ship->FromShipM(FVector(.527,-.071,.02)), Run.Across);
		Walker->StandUpAboard(Run.Across);
		PC->SetViewTarget(Walker);
		Next();
		return;
	}
	const auto* Cabin=Ship->CabinEquipment();
	if (!Cabin || !Cabin->Reader(true) || !Ship->HasServiceHatch())
	{
		Run.Check(false,TEXT("V7 cabin reader and port hatch available"));
		Run.Next(*Camera);
		return;
	}
	const double T=Run.Timer;
	auto* Worker=Run.Mechanic.Get();
	const auto* Visit=Fitter::Active(*Ship);
	if (TestPhase>1 && (!Worker || (TestPhase<8 && !Visit)))
	{
		Run.Check(false,TEXT("resident reached the hatch and stayed through inspection"));
		Run.Next(*Camera);
		return;
	}
	const auto Sample = [this,&Run,DeltaSeconds,T,Visit,Worker](const TCHAR* Picture=nullptr)
	{
		const FString File=Picture ? FString(Picture)+TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Data=MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("phase"),TestPhase);
		Data->SetNumberField(TEXT("time_s"),T);
		Data->SetNumberField(TEXT("frame_ms"),1000.*DeltaSeconds);
		Data->SetNumberField(TEXT("hatch"),Ship->ServiceHatchState());
		Data->SetNumberField(TEXT("testing"),Fitter::Checking(*Ship));
		Data->SetNumberField(TEXT("avionics"),Fitter::Lamp(*Ship,ESpaceBay::Avionics));
		Data->SetNumberField(TEXT("cooler"),Fitter::Lamp(*Ship,ESpaceBay::Cooler));
		Data->SetStringField(TEXT("button"),Fitter::Key(*Ship));
		Data->SetStringField(TEXT("focus"),Walker->FocusPrompt());
		Data->SetStringField(TEXT("spoken"),MenuStack.Page().SpokenLine);
		if (Worker)
		{
			const FVector Local=Ship->ToShipM(Worker->Feet());
			Data->SetNumberField(TEXT("x_m"),Local.X);
			Data->SetNumberField(TEXT("y_m"),Local.Y);
			Data->SetNumberField(TEXT("z_m"),Local.Z);
			Data->SetStringField(TEXT("fitter"),Worker->Name());
			Data->SetStringField(TEXT("task"),Worker->Doing());
			Data->SetBoolField(TEXT("talking"),Worker->InDialogue());
			Data->SetBoolField(TEXT("visible"),Worker->HasAppearance() && !Worker->IsHidden());
			Data->SetBoolField(TEXT("assigned"),Visit && Visit->Resident()==Worker);
			if (Visit)
			{
				FVector GoalCm=Worker->Feet();
				double StalledSec=.0;
				Data->SetNumberField(TEXT("waypoints"),Visit->Waypoints(GoalCm,StalledSec));
				const FVector Way=Ship->ToShipM(GoalCm);
				Data->SetNumberField(TEXT("next_x_m"),Way.X);
				Data->SetNumberField(TEXT("next_y_m"),Way.Y);
				Data->SetNumberField(TEXT("blocked_s"),StalledSec);
			}
		}
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory / File,false,false);
			Data->SetStringField(TEXT("image"),File);
			Run.Images.Add(File);
			UE_LOG(LogRaiderAir, Display, TEXT("[raider-air] %s  %.1fs / %s  hatch %.2f, focus '%s'"),
				Picture,T,*Fitter::Key(*Ship),Ship->ServiceHatchState(),*Walker->FocusPrompt());
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
		Run.NextSample=T+.125;
	};
	const auto Shot = [this,PC,&Run](const FVector& Eye, const FVector& Subject, const float Lens)
	{
		Camera->SetActorLocationAndRotation(Eye,FRotationMatrix::MakeFromXZ(Subject-Eye,Run.Vertical).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Lens);
		if (PC->GetViewTarget()!=Camera) { PC->SetViewTarget(Camera); }
		if (AHUD* Overlay=PC->GetHUD()) { Overlay->bShowHUD=false; }
	};
	ASpaceCharacter::FCommands Walk;
	const auto Aim = [this,&Walk](const FVector& TargetCm)
	{
		const auto Q=Ship->GetActorQuat();
		const FVector Now=Q.UnrotateVector(Walker->LookDirection());
		const FVector Want=Q.UnrotateVector(TargetCm-Walker->InteractionHeadCm()).GetSafeNormal();
		Walk.YawRad=FMath::FindDeltaAngleRadians(FMath::Atan2(Now.Y,Now.X),FMath::Atan2(Want.Y,Want.X));
		Walk.PitchRad=FMath::Asin(FMath::Clamp(Want.Z,-1.,1.))-FMath::Asin(FMath::Clamp(Now.Z,-1.,1.));
	};
	const auto Use = [this,&Run,&Walk,T](const FString& What, double After)
	{
		if (T<After || Run.ClickedSec>=0. || FScreenshotRequest::IsScreenshotRequested()) { return; }
		const FString Prompt=Walker->FocusPrompt();
		const bool bHit=Prompt.Contains(What);
		if (!bHit && T<After+1.6) { return; }
		Run.Check(bHit,FString::Printf(TEXT("F at %s, prompt '%s'"),*What,*Prompt));
		Walk.bUse=bHit;
		Run.ClickedSec=T;
	};
	const auto Since=[&Run,T]() { return Run.ClickedSec>=.0 ? T-Run.ClickedSec : -1.; };
	if (T>=Run.NextSample) { Sample(); }
	switch (TestPhase)
	{
	case 1:
	{
		auto* Display=Cabin->Reader(true);
		for (const FSpaceScreenButton& Key : Display->Buttons())
		{
			if (Key.Id!=TEXT("CALL FITTER")) { continue; }
			const FVector2D UV=Key.RectUV.GetCenter();
			const FVector2D Size=Display->PhysicalSizeCm();
			Aim(Display->GetComponentTransform().TransformPosition(FVector(0.,(.5-UV.X)*Size.X,(.5-UV.Y)*Size.Y)));
		}
		if (T>1.11) { Sample(TEXT("01_call")); }
		Use(TEXT("CALL FITTER"),1.6);
		if (Since()>.8)
		{
			if (!Visit || !Visit->Resident())
			{
				for (AActor* Local : Outpost->Folk())
				{
					if (auto* Hand=Cast<ASpaceNpc>(Local);
						Hand && (Hand->Trade()==TEXT("mechanic") || Hand->Trade()==TEXT("engineer")))
					{
						UE_LOG(LogRaiderAir,Display,TEXT("[raider-air] service resident %s %.1fm talk %d eligible %d hidden %d doing %s"),
							*Hand->Name(),.01*FVector::Dist(Hand->Feet(),Run.FieldCm),Hand->CanConverse(),Fitter::CanAsk(Ship,*Hand),
							Hand->IsHidden(),*Hand->Doing());
					}
				}
				Run.Check(false,TEXT("engineering request assigned a local fitter"));
				Run.Next(*Camera);
				return;
			}
			Worker=Visit->Resident();
			Run.Mechanic=Worker;
			Run.Check(Worker->BelongsTo()==Outpost && Worker->CanConverse(),
				FString::Printf(TEXT("dispatched %s from %s"),*Worker->Name(),*Worker->Doing()));
			Walker->SetFirstPerson(false);
			Walker->PlaceOnFloor(Planet,Run.At(3.14,-4.45,.01),Run.Across);
			Next();
		}
		break;
	}
	case 2:
	{
		const FVector Ground=Worker->Feet();
		const FVector In=FVector::VectorPlaneProject(Run.FieldCm-Ground,Run.Vertical).GetSafeNormal(UE_SMALL_NUMBER,Run.Ahead);
		const FVector Side=FVector::CrossProduct(Run.Vertical,In);
		Shot(Ground-In*386.+Side*223.+Run.Vertical*209., Ground+Run.Vertical*112.+In*156., 57.f);
		if (T>2.73) { Sample(TEXT("02_workshop")); }
		if (Visit->Step()==Step::Ready && T>3.2)
		{
			const double Offset=FVector::Dist(Ground,Run.At(4.97,-3.92,.01));
			Run.Check(Offset<82. && Worker->HasAppearance() && !Worker->IsHidden(),
				FString::Printf(TEXT("resident reached assigned stop in %.1fs, %.1f cm from mark"),T,Offset));
			Next();
		}
		break;
	}
	case 3:
		Shot(Run.At(6.74,-8.09,1.5),Run.At(3.91,-3.48,1.29),58.f);
		if (T>1.21) { Sample(TEXT("03_walkaround")); }
		if (T>1.64)
		{
			Walker->SetFirstPerson(true);
			PC->SetViewTarget(Walker);
			if (AHUD* Overlay=PC->GetHUD()) { Overlay->bShowHUD=true; }
			Next();
		}
		break;
	case 4:
	case 7:
	{
		const bool bReport=TestPhase==7;
		if (Run.ClickedSec<.0)
		{
			Aim(Worker->Feet()+Run.Vertical*144.);
			Use(Worker->Name(),1.08);
		}
		if (Since()>.60 && TestNote==0)
		{
			const bool bQuestion=Worker->InDialogue() && MenuStack.IsOpen()
				&& MenuStack.Find(bReport ? TEXT("Did she pass") : TEXT("What do you need"));
			Run.Check(bQuestion,TEXT("resident offers contextual preflight response"));
			if (bQuestion) { MenuStack.Pick(); }
			TestNote=1;
		}
		if (Since()>1.64) { Sample(bReport ? TEXT("07_readout") : TEXT("04_talk")); }
		if (Since()>2.7)
		{
			const bool bHeard=MenuStack.Page().SpokenLine.Contains(bReport
				? Visit->Passed() ? TEXT("green") : TEXT("bad reading")
				: TEXT("Open the panel"));
			Run.Check(bHeard, FString::Printf(TEXT("mechanic says '%s'"),*MenuStack.Page().SpokenLine));
			MenuStack.Close();
			Next();
		}
		break;
	}
	case 5:
		Aim(Ship->FromShipM(FVector(3.25,-2.93,.15)));
		Use(TEXT("Open port service hatch"),1.);
		if (Since()>.53) { Sample(TEXT("05_opening")); }
		if (Since()>1.34)
		{
			Run.Check(Visit->Step()==Step::Reading && Ship->ServiceHatchState()>.99,TEXT("panel exposed, read started"));
			Next();
		}
		break;
	case 6:
		Aim(Ship->FromShipM(FVector(3.56,-2.83,.13)));
		if (Fitter::Checking(*Ship)>=0) { TestNote |= 1<<Fitter::Checking(*Ship); }
		if (T>1.17) { Sample(TEXT("06_lamp_test")); }
		if (T>3.32)
		{
			const bool bGreen=Fitter::Lamp(*Ship,ESpaceBay::Avionics)==3 && Fitter::Lamp(*Ship,ESpaceBay::Cooler)==3;
			Run.Check(TestNote==3 && Visit->Step()==Step::Report && Visit->Passed()==bGreen,
				TEXT("both lamps tested, verdict follows fitted hardware"));
			Next();
		}
		break;
	default:
		Aim(Ship->FromShipM(FVector(3.25,-2.93,-.58)));
		Use(TEXT("Close port service hatch"),1.);
		if (Since()>1.18)
		{
			Walker->SetFirstPerson(false);
			Shot(Run.At(7.98,-9.46,2.17),Run.At(4.,-3.86,1.18),64.f);
		}
		if (Since()>2.35) { Sample(TEXT("08_clear")); }
		if (Since()>3.26)
		{
			Run.Check(!Visit && !Worker->InDialogue() && Ship->ServiceHatchState()<.01,TEXT("panel secured, fitter released"));
			Run.Next(*Camera);
		}
		break;
	}
	Walker->Script=Walk;
}

// A single continuous exposure follows one airframe from the pad through
// a heat cycle, a low pass and a move to orbit. -WeatherQA=rain, snow or
// clear sets the planet's weather. Nothing writes directly to the film.
void ASpaceGameMode::TickRaiderGlassTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this,&Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.MinTipErrorCm = 1.e8;
		Run.ShadeStart = Run.Aim;
		Run.Window = {};
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-glass"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false,TEXT("Wyvern and departure pad present"));
			Run.Next(*Camera);
			return;
		}
		if (Ship->Class().Id != TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet,Outpost->Pads()[0]);
		Ship->SetRamp(false);
		Ship->SnapParts(1.,0.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin,1);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->Script = ASpaceShip::FCommands();
		PC->SetViewTarget(Ship);
		Run.FieldCm = Ship->GetActorLocation();
		Run.Vertical = Planet->UpAt(Run.FieldCm);
		Run.Ahead = Ship->GetActorForwardVector();
		if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = Run.bCheckShade; }
		Next();
		return;
	}

	const auto* Glass = Ship->GlassEquipment();
	USpaceDiegeticScreenComponent* Panel = Ship->CockpitMfd(1);
	if (!Glass || !Panel)
	{
		Run.Check(false,TEXT("coated canopy and status instrument fitted"));
		Run.Next(*Camera);
		return;
	}
	const auto& Film = Glass->Pane;
	const auto& Air = Glass->Air;
	const double T = Run.Timer;
	if (Run.bCheckShade)
	{
		// Sample the rendered mesh and the glove sockets together every
		// tick the arm is in motion, independently of the requested pose.
		auto& Touch = Run.Window;
		const bool bHeat = TestPhase==4 || TestPhase==8;
		Touch.Time = Ship->WindowTouchSeconds(bHeat);
		Touch.Key = bHeat ? wyvern::helm::Demist : wyvern::helm::Tint;
		const auto* Screen = Ship->CockpitMfd(wyvern::helm::Display(Touch.Key));
		const auto* Key = Glass->Cap(bHeat);
		if (Touch.Time>=0. && Key && Screen && Walker->Animation() && Walker->GetMesh())
		{
			const FHelmPilotHand Hand(*Ship,*Walker->GetMesh(),*Walker->Animation(),bHeat);
			const auto Socket=wyvern::helm::SocketCm(Touch.Key);
			const double Depth=wyvern::helm::ContactCm(Touch.Key).x-Socket.x;
			const auto& Cap=Key->GetRelativeTransform();
			const auto& Bezel=Screen->GetRelativeTransform();
			const FVector Tip=Cap.TransformPosition(FVector(Depth,0.,bHeat ? 0. : .78));
			const FVector Axis=Bezel.GetRotation().UnrotateVector(Cap.GetRotation().GetUpVector());
			Touch.TravelMm = 10.*(Socket.x-Bezel.InverseTransformPosition(Cap.GetLocation()).X);
			Touch.RollDeg = FMath::RadiansToDegrees(FMath::Atan2(-Axis.Y,Axis.Z));
			Touch.ErrorCm = FVector::Dist(Hand.IndexTip,Tip);
		}
	}
	const auto Capture = [this,&Run,&Film,&Air,Glass,T,DeltaSeconds](const TCHAR* Picture = nullptr)
	{
		const FString File = Picture ? FString(Picture)+TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("phase"),TestPhase);
		Data->SetNumberField(TEXT("time_s"),T);
		Data->SetNumberField(TEXT("frame_ms"),DeltaSeconds*1000.);
		Data->SetNumberField(TEXT("speed_mps"),Ship->SpeedMps());
		Data->SetNumberField(TEXT("altitude_m"),Ship->AltitudeM());
		Data->SetNumberField(TEXT("air"),Air.Column);
		Data->SetNumberField(TEXT("shower"),Air.Shower);
		Data->SetNumberField(TEXT("snow_fraction"),Air.Solid);
		Data->SetBoolField(TEXT("roof"),Air.Covered);
		Data->SetBoolField(TEXT("heater"),Film.Heater);
		Data->SetNumberField(TEXT("heat"),Film.Heat);
		Data->SetNumberField(TEXT("wet"),Film.Water);
		Data->SetNumberField(TEXT("rime"),Film.Rime);
		Data->SetNumberField(TEXT("impact"),Film.Impact);
		Data->SetNumberField(TEXT("runoff_mps"),Film.Flow.y);
		if (Run.bCheckShade)
		{
			Data->SetNumberField(TEXT("filter"),static_cast<int32>(Glass->Filter.Mode));
			Data->SetNumberField(TEXT("tint"),Glass->Filter.Tint);
			Data->SetNumberField(TEXT("beam"),Glass->Filter.Beam);
			Data->SetNumberField(TEXT("button"),Ship->FocusedCockpitSwitch());
			Data->SetBoolField(TEXT("hints"),Ship->ShowsFlightHints());
			Data->SetStringField(TEXT("action"),Ship->CockpitSwitchAction());
			if (Run.Window.Time>=0.)
			{
				Data->SetNumberField(TEXT("contact_s"),Run.Window.Time);
				Data->SetNumberField(TEXT("contact_key"),Run.Window.Key);
				Data->SetNumberField(TEXT("contact_error_cm"),Run.Window.ErrorCm);
				Data->SetNumberField(TEXT("plunger_mm"),Run.Window.TravelMm);
				Data->SetNumberField(TEXT("dial_deg"),Run.Window.RollDeg);
			}
			if (Run.MinTipErrorCm<1.e7) { Data->SetNumberField(TEXT("best_fingertip_cm"),Run.MinTipErrorCm); }
			if (const auto* Left=Glass->Pointer(false))
			{
				Data->SetNumberField(TEXT("filter_index_cm"),-Left->GetRelativeLocation().Y);
			}
			if (const auto* Right=Glass->Pointer(true))
			{
				Data->SetNumberField(TEXT("heat_index_cm"),Right->GetRelativeLocation().Y);
			}
		}
		if (const auto* Coating = Ship->AirframeFinish())
		{
			const auto& State = Coating->Surface();
			Data->SetNumberField(TEXT("paint_water"),State.Water);
			Data->SetNumberField(TEXT("paint_snow"),State.Snow);
			Data->SetNumberField(TEXT("paint_dust"),State.Dust);
			Data->SetNumberField(TEXT("paint_heat"),State.Heat);
			Data->SetNumberField(TEXT("paint_uploads"),Coating->UpdateCount());
		}
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory/File,false,false);
			Data->SetStringField(TEXT("image"),File);
			Run.Images.Add(File);
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
		Run.NextSample = T+.093;
	};
	if (T>=Run.NextSample || (Run.bCheckShade && Run.Window.Time>=0.)) { Capture(); }
	ASpaceShip::FCommands Input;
	if (Run.bCheckShade)
	{
#include "SpaceRaiderShadeTest.inl"
		Ship->Script = Input;
		return;
	}
	if (TestPhase==1)
	{
		if (T>6.8) { Capture(TEXT("01_parked")); }
		if (T>7.24)
		{
			const auto Pattern = Planet->Climate().pattern;
			if (Run.bCheckFinish)
			{
				const auto* Surface = Ship->AirframeFinish();
				const bool bOriginal = FParse::Param(FCommandLine::Get(),TEXT("NoWyvernFinish"));
				Run.Check(bOriginal ? Surface==nullptr : Surface && Surface->ExteriorSlots()>4 && Surface->CockpitSlots()>4,
					TEXT("requested hull and cockpit paint installed"));
				if (Surface)
				{
					const auto& FilmOnWing=Surface->Surface();
					Run.Check(Surface->InSync(),TEXT("exterior panels carry the same live surface values"));
					if (Pattern==planet::WeatherPattern::Rain)
					{
						Run.Check(FilmOnWing.Water>.80 && FilmOnWing.Snow<.01,TEXT("rain wetting the wing"));
					}
					else if (Pattern==planet::WeatherPattern::Snow)
					{
						Run.Check(FilmOnWing.Snow>.55 && FilmOnWing.Water<.01,TEXT("snow deposited on the upper hull"));
					}
					else if (Pattern==planet::WeatherPattern::Clear)
					{
						Run.Check(FilmOnWing.Snow<.01 && FilmOnWing.Water<.01,TEXT("fairing remains dry"));
					}
				}
			}
			Run.Check(Air.Column>.7 && !Air.Covered && !Film.Heater,TEXT("parked under open sky, heater off"));
			if (Pattern==planet::WeatherPattern::Rain)
			{
				Run.Check(Air.Shower>.8 && Film.Water>.76 && Film.Rime<.005 && Film.Impact>.55,
					TEXT("liquid precipitation forms beads and impacts"));
			}
			else if (Pattern==planet::WeatherPattern::Snow)
			{
				Run.Check(Air.Shower>.8 && Film.Rime>.72 && Film.Impact<.005,TEXT("frozen precipitation advances on the frame"));
			}
			else if (Pattern==planet::WeatherPattern::Clear)
			{
				Run.Check(Film.Water<.005 && Film.Rime<.005,TEXT("clear sky, clean glass"));
			}
			Next();
		}
	}
	else if (TestPhase==2)
	{
		if (TestNote==0)
		{
			Camera->AttachToActor(Ship,FAttachmentTransformRules::KeepWorldTransform);
			const FVector From(1073.,-93.,204.);
			const FVector To(705.,0.,129.5);
			Camera->SetActorRelativeLocation(From);
			Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(To-From,FVector::UpVector).Rotator());
			Camera->GetCameraComponent()->SetFieldOfView(37.f);
			PC->SetViewTarget(Camera);
			++TestNote;
		}
		if (T>2.) { Capture(TEXT("02_outside")); }
		if (Run.bCheckFinish && T>2.48)
		{
			struct FPlace { FVector From; FVector To; float Fov; const TCHAR* Shot; };
			static const FPlace Poses[] = {
				{{-2.71,-6.46,2.966},{-2.52,-5.69,1.458},58.f,TEXT("02b_filler")},
				{{5.40,-4.42,.64},{3.2,-2.74,.20},62.f,TEXT("02c_service")},
				{{1.52,-8.22,5.74},{-3.81,-7.1,1.05},48.f,TEXT("02d_repaint")},
				{{13.65,-2.74,2.},{11.86,-1.10,.61},61.f,TEXT("02e_prow")}
			};
			const int32 Stage = FMath::Clamp(FMath::FloorToInt((T-2.48)/1.47),0,3);
			const FPlace& Lens = Poses[Stage];
			Camera->SetActorRelativeLocation(Lens.From*100.);
			Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(Lens.To-Lens.From,FVector::UpVector).Rotator());
			Camera->GetCameraComponent()->SetFieldOfView(Lens.Fov);
			if (T>3.39+Stage*1.47) { Capture(Lens.Shot); }
		}
		if (T>(Run.bCheckFinish ? 8.51 : 2.48))
		{
			Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			PC->SetViewTarget(Ship);
			Next();
		}
	}
	else if (TestPhase==3)
	{
		const FVector Target = Panel->GetRelativeTransform().TransformPosition(FVector(0.,(.5-.61)*34.,(.5-.875)*22.));
		const FRotator AimDeg = (Target-Ship->CockpitEyeLocalM()*100.).Rotation();
		const FVector2D Want(FMath::DegreesToRadians(AimDeg.Yaw),FMath::DegreesToRadians(AimDeg.Pitch));
		Input.bLook = true;
		Input.Look = Want-Run.Aim;
		Run.Aim = Want;
		if (T>1.57) { Capture(TEXT("03_glass_heater")); }
		if (T>2. && TestNote==0)
		{
			const bool bHover = Ship->FocusedCockpitMfd()==1 && Panel->HoveredButtonId()==TEXT("mfd_sts_glass");
			Run.Check(bHover,FString::Printf(TEXT("heater selected by pilot ray, hover %s"),*Panel->HoveredButtonId()));
			Input.bPanelClick = bHover;
			if (!bHover) { Panel->ClickAtUV(FVector2D(.61,.875)); }
			++TestNote;
		}
		if (T>2.12)
		{
			Run.Check(Film.Heater,TEXT("heater latched from STS"));
			Next();
		}
	}
	else if (TestPhase==4)
	{
		if (T>.64) { Capture(TEXT("04_thaw")); }
		if (T>4.7) { Capture(TEXT("05_heated")); }
		if (T>5.13)
		{
			Run.Check(Film.Heater && Film.Heat>.975 && Film.Rime<.04 && Film.Water<.49,
				TEXT("heated pane sheds ice and water in the same storm"));
			FString CommandId;
			const bool bOff = Panel->ClickAtUV(FVector2D(.61,.875),&CommandId);
			Run.Check(bOff && CommandId==TEXT("mfd_sts_glass") && !Film.Heater,TEXT("heater off"));
			Next();
		}
	}
	else if (TestPhase==5)
	{
		Input.Up = T<3.4 ? 1. : 0.;
		Input.Forward = T>2.64 ? .92 : 0.;
		if (T>4.84) { Capture(TEXT("06_lift")); }
		if (T>5.41)
		{
			Run.Check(!Ship->IsLanded() && Ship->SpeedMps()>20. && Film.Heat<.23,
				TEXT("climbing on a cooling pane"));
			Next();
		}
	}
	else if (TestPhase==6)
	{
		Input.Forward = 1.;
		Input.RollRad = T>1.12 && T<1.83 ? .73*DeltaSeconds : 0.;
		if (T>3.1) { Capture(TEXT("07_runoff")); }
		if (T>3.55)
		{
			Run.Check(Ship->SpeedMps()>41. && (Film.Water<.013 || Film.Flow.y>.1),
				TEXT("airflow takes running beads toward the arch"));
			Ship->PlaceInFlight(Planet,Run.FieldCm+Run.Vertical*13800000.,Run.Ahead,Run.Vertical);
			Ship->SetThirdPersonCamera(false);
			PC->SetViewTarget(Ship);
			Next();
		}
	}
	else
	{
		if (T>5.3) { Capture(TEXT("08_orbit")); }
		if (T>5.84)
		{
			Run.Check(Air.Shower<.001 && Film.Rime<.001 && Film.Water<.001 && Film.Impact<.001,
				TEXT("all deposits clear above the atmosphere"));
			Run.Next(*Camera);
		}
	}
	Ship->Script = Input;
}

void ASpaceGameMode::TickRaiderTouchdownTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		TestNote = 0;
		Run.Timer = Run.NextSample = 0.;
	};
	if (TestPhase==0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-touchdown"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false,TEXT("outpost and Wyvern available"));
			Run.Next(*Camera);
			return;
		}
		const ASpaceShip::FPad& Pad = Outpost->Pads()[0];
		if (Ship->Class().Id!=TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet,Pad);
		Ship->SnapParts(1.,1.);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin,1);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::GearFloods,1);
		Ship->Script = ASpaceShip::FCommands();
		Run.FieldCm = Pad.CentreCm;
		Run.Vertical = Pad.Up;
		Run.Ahead = Ship->GetActorForwardVector();
		Run.Across = Ship->GetActorRightVector();
		if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = false; }
		Camera->AttachToActor(Ship,FAttachmentTransformRules::KeepWorldTransform);
		PC->SetViewTarget(Camera);
		Next();
		return;
	}

	const auto* Rig = Ship->LandingEquipment();
	if (!Rig)
	{
		Run.Check(false,TEXT("all six pressure gear assets mounted"));
		Run.Next(*Camera);
		return;
	}
	if (PC->GetViewTarget()!=Camera) { PC->SetViewTarget(Camera); }
	const auto Aim = [this](const FVector& EyeM, const FVector& AtM, const float Fov)
	{
		Camera->SetActorRelativeLocation(EyeM*100.);
		Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(AtM-EyeM,FVector::UpVector).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(Fov);
	};
	const double T = Run.Timer;
	const double DeckM = FVector::DotProduct(Ship->GetActorLocation()-Run.FieldCm,Run.Vertical)*.01;
	const double Gear = Ship->GearState();
	const auto HeightCm = [&Run,Rig](int32 Id)
	{
		return FVector::DotProduct(Rig->SoleCm(Id)-Run.FieldCm,Run.Vertical);
	};
	const double ClearanceCm = FMath::Max3(FMath::Abs(HeightCm(0)),FMath::Abs(HeightCm(1)),FMath::Abs(HeightCm(2)));
	const auto Record = [this,&Run,Rig,&HeightCm,T,DeckM,Gear,DeltaSeconds](const TCHAR* Picture=nullptr)
	{
		const FString File = Picture ? FString(Picture)+TEXT(".png") : FString();
		if (Picture && (Run.Images.Contains(File) || FScreenshotRequest::IsScreenshotRequested())) { return; }
		auto Point = MakeShared<FJsonObject>();
		Point->SetNumberField(TEXT("phase"),TestPhase);
		Point->SetNumberField(TEXT("time_s"),T);
		Point->SetNumberField(TEXT("frame_ms"),DeltaSeconds*1000.);
		Point->SetNumberField(TEXT("above_pad_m"),DeckM);
		Point->SetNumberField(TEXT("speed_mps"),Ship->SpeedMps());
		Point->SetNumberField(TEXT("gear"),Gear);
		Point->SetNumberField(TEXT("doors"),Rig->Opening());
		Point->SetNumberField(TEXT("weight_count"),Rig->Weighted());
		Point->SetNumberField(TEXT("stroke_cm"),Ship->GearStrokeM()*100.);
		Point->SetNumberField(TEXT("ramp"),Ship->RampState());
		Point->SetNumberField(TEXT("sag_deg"),Rig->RampDeg());
		Point->SetNumberField(TEXT("toe_ground_cm"),Rig->ToeHeightM()*100.);
		Point->SetBoolField(TEXT("landed"),Ship->IsLanded());
		for (int32 I=0; I<spaceflight::leg::Count; ++I)
		{
			const auto& Joint = Rig->Position(I);
			const FString Prefix = I==0 ? TEXT("nose_") : I==1 ? TEXT("port_") : TEXT("starboard_");
			Point->SetNumberField(Prefix+TEXT("deck_cm"),HeightCm(I));
			Point->SetNumberField(Prefix+TEXT("stroke_cm"),Joint.Scale*Joint.Stroke*100.);
			Point->SetNumberField(Prefix+TEXT("residual_cm"),Joint.Residual*100.);
			Point->SetNumberField(Prefix+TEXT("lean_deg"),FMath::RadiansToDegrees(FMath::Acos(Joint.Normal.z)));
		}
		if (Picture)
		{
			FScreenshotRequest::RequestScreenshot(Run.Directory/File,false,false);
			Point->SetStringField(TEXT("image"),File);
			Run.Images.Add(File);
			UE_LOG(LogRaiderAir,Display,TEXT("[raider-air] %s gear %.2f loaded %d pitch %.2f stroke %.2fcm"),
				*File,Gear,Rig->Weighted(),Rig->RampDeg(),Ship->GearStrokeM()*100.);
		}
		Run.Samples.Add(MakeShared<FJsonValueObject>(Point));
		Run.NextSample = T+.045;
	};
	if (T>=Run.NextSample) { Record(); }
	ASpaceShip::FCommands Input;
	switch (TestPhase)
	{
	case 1:
		Aim(FVector(-.02,4.96,-.80),FVector(-2.26,3.13,-.835),52.f);
		if (T>2.32) { Record(TEXT("01_weight")); }
		if (T>2.79)
		{
			Run.Check(Rig->Weighted()==3 && ClearanceCm<3.5,
				FString::Printf(TEXT("static, %d feet loaded, worst distance to deck %.2fcm"),Rig->Weighted(),ClearanceCm));
			Next();
		}
		break;
	case 2:
		Aim(FVector(10.07,1.62,-.84),FVector(7.46,0.,-.95),53.f);
		if (T>.91) { Record(TEXT("02_ankle")); }
		if (T>1.34) { Next(); }
		break;
	case 3:
		Aim(FVector(-13.48,2.69,-.81),FVector(-10.13,.12,-.997),60.f);
		if (T>1.06) { Record(TEXT("03_toe")); }
		if (T>1.45 && !TestNote)
		{
			Run.Check(Ship->IsRampOpen() && FMath::Abs(Rig->RampDeg())<2.,
				FString::Printf(TEXT("flat berth ramp compensation %.3fdeg"),Rig->RampDeg()));
			Run.Check(Ship->SetRamp(false),TEXT("closing ramp"));
			TestNote = 1;
		}
		if (TestNote && Ship->IsRampShut()) { Next(); }
		break;
	case 4:
		Aim(FVector(-5.59,5.61,-1.16),FVector(-2.36,3.16,-.93),62.f);
		Input.Up = DeckM<12. ? .79 : .0;
		if (DeckM>4.) { Record(TEXT("04_extension")); }
		if (DeckM>12.)
		{
			Run.Check(Rig->Weighted()==0 && !Ship->IsLanded(),TEXT("shoes unloaded on lift"));
			Input.bGear = true;
			Next();
		}
		break;
	case 5:
		Aim(FVector(7.66,2.85,-1.625),FVector(7.39,0.,-.63),55.f);
		Run.bDoorSafe &= Gear<.28 || Rig->Opening()>.99;
		if (Gear<.655) { Record(TEXT("05_fold")); }
		if (Ship->IsGearUp())
		{
			Run.Check(Run.bDoorSafe && Rig->Opening()<.01,TEXT("legs retract before the covers close"));
			Next();
		}
		break;
	case 6:
		Aim(FVector(7.17,1.391,-3.92),FVector(7.52,.11,-.255),54.f);
		if (T>1.16) { Record(TEXT("06_sealed")); }
		if (T>1.65)
		{
			const auto Nose = Ship->ToShipM(Rig->SoleCm(0));
			const auto Main = Ship->ToShipM(Rig->SoleCm(1));
			Run.Check(Nose.Z>-.421 && Main.Z>-.316,
				FString::Printf(TEXT("treads behind covers, z %.3f and %.3fm"),Nose.Z,Main.Z));
			Input.bGear = true;
			Next();
		}
		break;
	case 7:
		Aim(FVector(-4.25,5.34,-2.4),FVector(-2.29,3.11,-.847),58.f);
		Run.bDoorSafe &= Gear<.28 || Rig->Opening()>.99;
		if (Gear>.43) { Record(TEXT("07_lower")); }
		if (Ship->IsGearDown())
		{
			Run.Check(Run.bDoorSafe && Rig->Opening()>.99,TEXT("covers clear the descending shoes"));
			Next();
		}
		break;
	case 8:
		Aim(FVector(-.089,5.66,-1.062),FVector(-2.26,3.136,-.94),54.f);
		Input.Up = Ship->IsLanded() ? 0. : DeckM>5. ? -.57 : -.263;
		Run.HighestStrokeM = FMath::Max(Run.HighestStrokeM,Ship->GearStrokeM());
		if (Ship->IsLanded())
		{
			if (Run.ClickedSec<0.) { Run.ClickedSec = T; }
			if (Ship->GearStrokeM()>.008 || T-Run.ClickedSec>.22) { Record(TEXT("08_pressure")); }
			if (T-Run.ClickedSec>1.04)
			{
				Run.Check(Rig->Weighted()==3 && ClearanceCm<3.5,
					FString::Printf(TEXT("touchdown, %d feet loaded, worst distance to deck %.2fcm"),Rig->Weighted(),ClearanceCm));
				Run.Check(Run.HighestStrokeM>.002 && Run.HighestStrokeM<.14,
					FString::Printf(TEXT("spring peak %.2fcm"),Run.HighestStrokeM*100.));
				Run.Check(Ship->SetRamp(true),TEXT("ramp released"));
				Next();
			}
		}
		break;
	default:
		Aim(FVector(-15.83,5.76,-.443),FVector(-7.98,.68,.48),57.f);
		if (Ship->IsRampOpen())
		{
			if (Run.LowestM>T) { Run.LowestM = T; }
			if (T>Run.LowestM+.51) { Record(TEXT("09_ready")); }
			if (T>Run.LowestM+1.)
			{
				Run.Check(Rig->Weighted()==3 && Ship->GearStrokeM()<.001 && FMath::Abs(Rig->RampDeg())<2.,
					TEXT("under load and settled, clear to board"));
				Run.Next(*Camera);
			}
		}
		break;
	}
	Ship->Script=Input;
}

// Two paths through the same boarding code. First observe the pilot and
// carriage from the aisle, then repeat through the player's own eyes.
void ASpaceGameMode::TickRaiderSeatTest(const float DeltaSeconds)
{
	FRaiderAirRun& Run = *RaiderAirRun;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const auto Next = [this, &Run]()
	{
		++TestPhase;
		Run.Timer = 0.;
	};
	if (TestPhase == 0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-seat"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false,TEXT("berth and Wyvern available"));
			Run.Next(*Camera);
			return;
		}
		if (Ship->Class().Id != TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet,Outpost->Pads()[0]);
		Ship->SnapParts(1.,1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin, 1);
		Ship->Script = ASpaceShip::FCommands();
		Walker->SetShip(Ship);
		Walker->SetFirstPerson(true);
		Walker->PlaceOnFloor(Planet, Ship->FromShipM(FVector(4.72, .04, .02)), Ship->GetActorForwardVector());
		PC->SetViewTarget(Walker);
		if (AHUD* Overlay = PC->GetHUD()) { Overlay->bShowHUD = false; }
		Next();
		if (Run.bCheckNavigator) { TestPhase=8; }
		return;
	}

	const auto* Transfer=Ship->TransferEquipment();
	if (Run.bCheckTransfer && (!Transfer || !Transfer->Paddle(0) || !Transfer->Paddle(1)
		|| !Transfer->Pedal(0) || !Transfer->Pedal(1) || !Ship->CockpitMfd(0) || !Ship->CockpitMfd(1)))
	{
		Run.Check(false,TEXT("P01 releases, foot controls and both panel carriers available"));
		Run.Next(*Camera);
		return;
	}
	const auto* Chair = Ship->PilotChairMesh();
	const auto* Animator = Walker->Animation();
	const auto* PilotMesh = Walker->GetMesh();
	const auto* Cockpit = Ship->FindComponentByClass<UCameraComponent>();
	if (!Chair || !Chair->GetStaticMesh() || !Animator || !Animator->HasPilotChairClips() || !PilotMesh || !Cockpit)
	{
		Run.Check(false,FString::Printf(TEXT("chair=%d sit/rise clips=%d body=%d cockpit=%d"),
			Chair && Chair->GetStaticMesh(), Animator && Animator->HasPilotChairClips(), PilotMesh!=nullptr, Cockpit!=nullptr));
		Run.Next(*Camera);
		return;
	}
	const auto Bone = [this, PilotMesh](const FName Id) { return Ship->ToShipM(PilotMesh->GetSocketLocation(Id))*100.; };
	const FVector Pelvis = Bone(TEXT("pelvis"));
	const FVector RootM = Ship->ToShipM(Walker->GetActorLocation());
	const auto& P = Ship->PilotChairPose();
	const bool bMotion = Ship->PilotChairMoving();
	const FTransform ChairView = Cockpit->GetRelativeTransform();
	const auto& Clip = Animator->PilotChair;
	const double T = Run.Timer;
	const double Travel = Ship->SeatTransitionProgress();
	const FHelmPilotHand Left(*Ship,*PilotMesh,*Animator,false);
	const FHelmPilotHand Right(*Ship,*PilotMesh,*Animator,true);
	if (bMotion)
	{
		Run.bSawSeatProp |= Walker->HasVisibleBackKit();
		if (Run.LastSeatFovDeg>0.)
		{
			Run.MaxFovStepDeg = FMath::Max(Run.MaxFovStepDeg,FMath::Abs(Cockpit->FieldOfView-Run.LastSeatFovDeg));
		}
		Run.LastSeatFovDeg = Cockpit->FieldOfView;
		const double Miss = FVector::Dist(Chair->GetRelativeLocation(),FVector(P.X*100.,P.Y*100.,0.));
		Run.MaxChairErrorCm = FMath::Max(Run.MaxChairErrorCm,Miss);
		if (Clip.Weight>.75f)
		{
			Run.bSawRiseClip |= Clip.bRising;
			Run.bSawSitClip |= !Clip.bRising;
		}
		if (P.Yaw > 15. && P.Yaw < 155.)
		{
			Run.PalmRestErrorCm = FMath::Min(Run.PalmRestErrorCm, FMath::Max(Left.Error(),Right.Error()));
			for (const TCHAR* Foot : {TEXT("foot_l"), TEXT("foot_r")})
			{
				const FVector FromAxis = Bone(FName(Foot))-Chair->GetRelativeLocation();
				Run.MaxFootSweepCm = FMath::Max(Run.MaxFootSweepCm,FromAxis.Size2D());
			}
		}
		if (Run.bTrackingEye)
		{
			const double StepCm = FVector::Dist(Run.LastChairEye.GetLocation(),ChairView.GetLocation());
			Run.MaxEyeStepCm = FMath::Max(Run.MaxEyeStepCm,StepCm);
			const double Turn = ChairView.GetRotation().AngularDistance(Run.LastChairEye.GetRotation());
			Run.MaxEyeStepDeg = FMath::Max(Run.MaxEyeStepDeg,FMath::RadiansToDegrees(Turn));
		}
		Run.LastChairEye = ChairView;
	}
	Run.bTrackingEye = bMotion;
	const auto SetView = [PC](AActor* Actor) { if (PC->GetViewTarget()!=Actor) { PC->SetViewTarget(Actor); } };
	ASpaceCharacter::FCommands Walk;
	ASpaceShip::FCommands Fly;
	const TCHAR* Picture = nullptr;
	const auto Shot = [&Run,&Picture](const TCHAR* Key)
	{
		const FString Name = FString(Key)+TEXT(".png");
		if (Picture || FScreenshotRequest::IsScreenshotRequested() || Run.Images.Contains(Name)) { return; }
		Picture = Key;
		Run.Images.Add(Name);
		FScreenshotRequest::RequestScreenshot(Run.Directory/Name,false,false);
	};
	constexpr int32 PassengerId=1867251;
	if (Run.bCheckNavigator && TestPhase>=8)
	{
#include "SpaceRaiderNavigatorTest.inl"
		return;
	}
	const int32 PhaseNumber = TestPhase;
	switch (TestPhase)
	{
	case 1:
	case 6:
		SetView(Walker);
		if (TestPhase == 1 && T > 1.43) { Shot(TEXT("01_ready")); }
		if (T > (TestPhase==1 ? 2.12 : 1.15))
		{
			if (RootM.X<5.13) { Walk.Forward=.46; }
			else
			{
				Run.Check(Ship->IsBySeat(Walker->GetActorLocation()) && Walker->IsAboard() && P.Yaw>168.,
					FString::Printf(TEXT("walk-up to open chair, x %.2f prompt %s"), RootM.X,*Walker->FocusPrompt()));
				const UCameraComponent* OnFoot = Walker->FindComponentByClass<UCameraComponent>();
				Run.LastSeatFovDeg = OnFoot ? OnFoot->FieldOfView : 0.;
				Run.bBackKitAtStart = Walker->HasVisibleBackKit();
				if (TestPhase==6 && Run.bCheckNavigator)
				{
					const bool bHeld=Ship->ReserveNavigator(PassengerId,TEXT("Ramp check"),true);
					Run.Check(bHeld && Ship->ReleaseNavigator(PassengerId),TEXT("cancel held guest before boarding"));
					const bool bResumed=Ship->ReserveNavigator(PassengerId,TEXT("Concurrent check"),true);
					Run.Check(bResumed && !Ship->NavigatorInAisle() && Ship->NavigatorInTransit(),
						TEXT("pilot enters first under a held P02 claim"));
					Run.NavTicket=Ship->NavigatorEquipment()->ClaimId();
				}
				Walk.bUse = true;
				Next();
			}
		}
		break;
	case 2:
	case 7:
		if (!Ship->HasPilot())
		{
			if (T>1.)
			{
				Run.Check(false,TEXT("use at helm accepted"));
				Run.Next(*Camera);
			}
			return;
		}
		if (TestPhase==2)
		{
			SetView(Camera);
			if (Camera->GetAttachParentActor()!=Ship) { Camera->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform); }
			// The copilot chair occupies the port wall. Observe the walk-up
			// from the aisle, then cut to the starboard side of the windscreen
			// to keep the pilot in view throughout the swivel.
			const bool bPort = Travel<.486 && bMotion;
			const FVector At = FVector(RootM.X,RootM.Y, .982+.16*(1.-P.Sitting));
			const FVector Lens = bPort ? FVector(4.88+.94*Travel,-.274-.149*Travel,1.56)
				: FVector(7.21+.34*P.Grasp[0],.973,1.59);
			Camera->SetActorRelativeLocation(Lens*100.);
			Camera->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(At-Lens,FVector::UpVector).Rotator());
			Camera->GetCameraComponent()->SetFieldOfView(bPort ? 87.f : 95.f);
			if (Travel>.177) { Shot(TEXT("02_step")); }
			if (Travel>.393) { Shot(TEXT("03_support")); }
			if (Travel>.552) { Shot(TEXT("04_pivot")); }
			if (Travel>.814) { Shot(TEXT("05_runner")); }
			if (!bMotion && T>3.62) { Shot(TEXT("06_grips")); }
		}
		else
		{
			SetView(Ship);
			if (Run.bCheckNavigator && !Run.bNavCalled && Travel>.24)
			{
				Run.bNavCalled=true;
				Run.Check(bMotion && Ship->ApproachNavigator(PassengerId) && !Ship->NavigatorReady(PassengerId),
					TEXT("approach queued during pilot swivel"));
			}
			if (Travel>.209) { Shot(TEXT("13_approach")); }
			if (Travel>.518) { Shot(TEXT("14_swing")); }
			if (!bMotion && T>3.82) { Shot(TEXT("15_forward")); }
		}
		if (T>4.26 && !bMotion)
		{
			Run.Check(Run.bSawSitClip && P.Yaw<.01 && Walker->IsSeatedInShip(),TEXT("pilot settled at detent"));
			Run.Check(Left.Error()<6. && Right.Error()<6. && Pelvis.Z>45. && Pelvis.Z<68.,
				FString::Printf(TEXT("pelvis %.1f wrist errors L %.1f R %.1f cm"),Pelvis.Z,Left.Error(),Right.Error()));
			Run.Check(FVector::Dist(ChairView.GetLocation(),Ship->CockpitEyeLocalM()*100.)<1.7,TEXT("cockpit eye handoff"));
			Run.Check(Run.bBackKitAtStart && !Run.bSawSeatProp && !Walker->HasVisibleBackKit(),TEXT("back kit stowed clear of the seat"));
			Run.Check(Run.MaxFovStepDeg<3.5,FString::Printf(TEXT("peak seat FOV increment %.2f deg"),Run.MaxFovStepDeg));
			if (TestPhase==2)
			{
				Camera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
				SetView(Ship);
				Next();
			}
			else
			{
				Run.Check(Run.MaxEyeStepCm<27. && Run.MaxEyeStepDeg<23.,
					FString::Printf(TEXT("peak camera step %.1fcm %.1fdeg"),Run.MaxEyeStepCm,Run.MaxEyeStepDeg));
				Run.Check(Run.PalmRestErrorCm<6., FString::Printf(TEXT("simultaneous wrist support %.1fcm"),Run.PalmRestErrorCm));
				Run.Check(Run.MaxChairErrorCm<.1 && Run.MaxFootSweepCm<55. && Run.MaxFootSweepCm>22.,
					FString::Printf(TEXT("spindle error %.2fcm, foot radius %.2fcm"),Run.MaxChairErrorCm,Run.MaxFootSweepCm));
				if (Run.bCheckNavigator)
				{
					TestPhase=14;
					Run.Timer=0.;
					Run.Aim=FVector2D::ZeroVector;
					if (AHUD* Overlay=PC->GetHUD()) { Overlay->bShowHUD=true; }
				}
				else if (Run.bCheckTransfer) { Run.Aim=FVector2D::ZeroVector; Next(); }
				else { Run.Next(*Camera); }
			}
		}
		break;
	case 3:
		if (T>.82) { Shot(TEXT("07_instruments")); }
		if (!Run.bCheckTransfer && T>1.48)
		{
			Fly.bLeave = true;
			Next();
		}
		break;
	case 4:
		if (bMotion)
		{
			if (Travel>.122) { Shot(TEXT("08_release")); }
			if (Travel>.443) { Shot(TEXT("09_turn")); }
			if (Travel>.791) { Shot(TEXT("10_stand")); }
		}
		if (!Ship->HasPilot())
		{
			Run.Check(Run.bSawRiseClip && Walker->IsAboard() && !Walker->IsSeatedInShip() && P.Yaw>168., TEXT("rose and regained the deck"));
			Run.Check(Walker->HasVisibleBackKit(),TEXT("back kit restored on the rig"));
			Run.Check(FVector::DotProduct(Walker->LookDirection(),Ship->GetActorForwardVector())<-.84,
				TEXT("facing along the aisle"));
			Next();
		}
		break;
	case 5:
		if (T>.62) { Shot(TEXT("11_aisle")); }
		if (T>1.08 && RootM.X>3.47) { Walk.Forward=.62; }
		if (T>2.53) { Shot(TEXT("12_return")); }
		if (T>3.04)
		{
			Run.Check(RootM.X<3.69 && Walker->IsAboard(),TEXT("walked aft after rising"));
			Walker->PlaceOnFloor(Planet, Ship->FromShipM(FVector(4.93,.29,.02)), Ship->GetActorForwardVector());
			Next();
		}
		break;
	}

	auto Point = MakeShared<FJsonObject>();
	if (Run.bCheckTransfer && Transfer)
	{
#include "SpaceRaiderTransferTest.inl"
	}
	Point->SetNumberField(TEXT("phase"),PhaseNumber);
	Point->SetNumberField(TEXT("time_s"),T);
	Point->SetNumberField(TEXT("frame_ms"),DeltaSeconds*1000.);
	Point->SetNumberField(TEXT("travel"),Travel);
	Point->SetBoolField(TEXT("motion"),bMotion);
	Point->SetNumberField(TEXT("clip_seconds"),Clip.Seconds);
	Point->SetNumberField(TEXT("clip_weight"),Clip.Weight);
	Point->SetNumberField(TEXT("spindle_deg"),P.Yaw);
	Point->SetStringField(TEXT("spindle_cm"),Chair->GetRelativeLocation().ToString());
	Point->SetStringField(TEXT("root_m"),RootM.ToString());
	Point->SetStringField(TEXT("eye_cm"),ChairView.GetLocation().ToString());
	Point->SetNumberField(TEXT("fov_deg"),Cockpit->FieldOfView);
	Point->SetBoolField(TEXT("back_kit"),Walker->HasVisibleBackKit());
	Point->SetStringField(TEXT("view_deg"),ChairView.Rotator().ToString());
	Point->SetStringField(TEXT("pelvis_cm"),Pelvis.ToString());
	Point->SetStringField(TEXT("foot_left_cm"),Bone(TEXT("foot_l")).ToString());
	Point->SetStringField(TEXT("foot_right_cm"),Bone(TEXT("foot_r")).ToString());
	Left.Write(*Point,TEXT("left"));
	Right.Write(*Point,TEXT("right"));
	if (Picture)
	{
		Point->SetStringField(TEXT("image"),Picture);
		UE_LOG(LogRaiderAir,Display,TEXT("[raider-air] %s progress %.2f spindle %.1f pelvis %.1f wrist errors %.1f %.1f cm"),
			Picture,Travel,P.Yaw,Pelvis.Z,Left.Error(),Right.Error());
	}
	Run.Samples.Add(MakeShared<FJsonValueObject>(Point));
	Walker->Script = Walk;
	Ship->Script = Fly;
}

// Approach a low ridge and recover on the actual instrument warning.
// Only the starting position is staged. This run exercises ordinary
// speed hold, bank, pitch and vertical thrust with live Arden terrain.
void ASpaceGameMode::TickRaiderTerrainTest(const float DeltaSeconds)
{
	using spaceflight::profile::Alert;
	FRaiderAirRun& Run = *RaiderAirRun;
	const auto Next = [this,&Run]()
	{
		++TestPhase;
		TestNote=0;
		Run.Timer=0.;
	};
	if (TestPhase==0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-terrain"))) { return; }
		if (Ship->Class().Id != TEXT("wyvern_v7") && SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Ship->SetClass(TEXT("wyvern_v7"));
		}
		Run.FieldCm = Planet->GroundUnder(Ship->GetActorLocation());
		Run.Vertical = Planet->UpAt(Run.FieldCm);
		const FVector Light = FVector::VectorPlaneProject(PlanetUnreal::Direction(planet::normalized(SunPlace())), Run.Vertical)
			.GetSafeNormal(UE_SMALL_NUMBER, Ship->GetActorRightVector());
		Run.Ahead = (FVector::CrossProduct(Light, Run.Vertical)-Light*.32).GetSafeNormal();
		const FVector Start = Planet->GroundUnder(Run.FieldCm+Run.Ahead*87000.);
		Ship->PlaceInFlight(Planet,Start+Run.Vertical*55700.,Run.Ahead,Run.Vertical);
		Ship->SnapParts(.0,.0);
		Ship->SeatPilot(Walker);
		Ship->SetThirdPersonCamera(false);
		Ship->Script=ASpaceShip::FCommands();
		GetWorld()->GetFirstPlayerController()->SetViewTarget(Ship);
		Next();
		return;
	}

	auto* Panel = Ship->CockpitMfd(0);
	if (!Panel || !Ship->HasWyvernRefit() || Run.Timer>21.)
	{
		Run.Check(false,FString::Printf(TEXT("flight profile and live NAV, phase %d within time limit"),TestPhase));
		Run.Next(*Camera);
		return;
	}
	const auto& Curve = Ship->GroundProfile();
	const double T=Run.Timer;
	const double Height=Ship->AltitudeM();
	const double Speed=Ship->SpeedMps();
	const FVector Up=Planet->UpAt(Ship->GetActorLocation());
	const FVector Normal=Ship->GetActorQuat().UnrotateVector(Up);
	const double Pitch=FMath::Asin(FMath::Clamp(Normal.X,-1.,1.));
	const double Roll=FMath::Atan2(-Normal.Y,Normal.Z);
	const double Rate=Ship->Velocity().Dot(Up)*.01;
	const double ProbeMs=Ship->TerrainScanMs();
	if (Curve.Live)
	{
		++Run.TraceFrames;
		Run.TraceDuration+=DeltaSeconds;
		if (ProbeMs>0.)
		{
			Run.TraceMs+=ProbeMs;
			Run.PeakTraceMs=FMath::Max(Run.PeakTraceMs,ProbeMs);
			++Run.TraceCount;
		}
	}
	Run.LowestM=FMath::Min(Run.LowestM,Height);
	const int32 PhaseNumber=TestPhase;
	const TCHAR* Picture=nullptr;
	const auto Shot = [&Run,&Picture](const TCHAR* Name)
	{
		const FString Key=FString(Name)+TEXT(".png");
		if (Picture || Run.Images.Contains(Key) || FScreenshotRequest::IsScreenshotRequested()) { return; }
		Picture=Name;
		Run.Images.Add(Key);
		FScreenshotRequest::RequestScreenshot(Run.Directory/Key,false,false);
	};
	ASpaceShip::FCommands Input;
	double WantPitch=0.;
	double WantRoll=0.;
	switch (TestPhase)
	{
	case 1:
		if (T>1.15 && TestNote==0)
		{
			FString DisplayAction;
			const bool bHit=Panel->ClickAtUV(FVector2D(.92,.053),&DisplayAction);
			Run.Check(bHit && DisplayAction==TEXT("mfd_tab_7"),TEXT("NAV active on left display"));
			Run.Check(!Curve.Live && Speed<8.,TEXT("quiet in hover"));
			++TestNote;
		}
		if (T>1.5)
		{
			Input.Forward=1.;
			if (Speed>111.)
			{
				Input.Forward=0.;
				Input.bToggleHold=true;
				Next();
			}
		}
		break;
	case 2:
	{
		const FVector Local=Panel->GetRelativeTransform().TransformPosition(FVector(0.,-4.,2.2));
		const FRotator AimDeg=(Local-Ship->CockpitEyeLocalM()*100.).Rotation();
		const FVector2D Want(FMath::DegreesToRadians(AimDeg.Yaw),FMath::DegreesToRadians(AimDeg.Pitch));
		Input.bLook=true;
		Input.Look=Want-Run.Aim;
		Run.Aim=Want;
		if (T>1.41) { Shot(TEXT("01_nav")); }
		if (T>1.91)
		{
			Run.Check(Curve.Live && Curve.Warning==Alert::Clear && Ship->Handling().HoldMps>84.,
				TEXT("trace clear with speed hold and view on the display"));
			Next();
		}
		break;
	}
	case 3:
		WantRoll=.63;
		if (T>1.84) { Shot(TEXT("02_bank")); }
		if (T>2.39)
		{
			Run.Check(FMath::RadiansToDegrees(Roll)>26. && Curve.Live && Curve.Warning==Alert::Clear,
				TEXT("banked pass still clear"));
			Next();
		}
		break;
	case 4:
		WantPitch=-.596;
		if (T>1.35) { Shot(TEXT("03_descent")); }
		if (Curve.Warning==Alert::Terrain && Curve.UntilSec<4.78) { Shot(TEXT("04_terrain")); }
		if (Curve.Warning==Alert::PullUp || Height<27. || Ship->IsLanded())
		{
			Shot(TEXT("05_recover"));
			Run.Check(Run.Images.Contains(TEXT("04_terrain.png")) && Curve.Warning==Alert::PullUp && Curve.UntilSec<=2.65,
				FString::Printf(TEXT("amber to red at %.1fm, %.1fs to clearance buffer"),Height,Curve.UntilSec));
			Next();
		}
		break;
	case 5:
		WantPitch=.38;
		Input.Forward=.63;
		// Keep lifting until the sink stops, even if a high-resolution
		// capture costs the pilot several rendered frames.
		Input.Up=Rate<.75 ? .77 : .14;
		if (T>.56) { Shot(TEXT("06_pull")); }
		if (T>2.43) { Shot(TEXT("07_clear")); }
		if (T>2.93)
		{
			Run.Check(!Ship->IsLanded() && Run.LowestM>6. && Curve.Warning==Alert::Clear && Rate>3.,
				FString::Printf(TEXT("recovered without contact, low point %.1fm and climb %.1fm/s"),Run.LowestM,Rate));
			Next();
		}
		break;
	case 6:
		Input.bBrake=true;
		if (T>3.4) { Shot(TEXT("08_hover")); }
		if (T>3.98)
		{
			Run.Check(!Curve.Live && Speed<7.,TEXT("profile asleep after braking"));
			Run.Check(Run.TraceCount>12 && Run.TraceFrames>Run.TraceCount,
				FString::Printf(TEXT("terrain scans %d in %d frames, %.2f Hz, mean %.3f ms, peak %.3f ms, %.3f ms/frame"),
					Run.TraceCount,Run.TraceFrames,Run.TraceCount/FMath::Max(.001,Run.TraceDuration),
					Run.TraceMs/FMath::Max(Run.TraceCount,1),Run.PeakTraceMs,Run.TraceMs/FMath::Max(Run.TraceFrames,1)));
			Run.Next(*Camera);
		}
		break;
	}
	if (!Input.bLook)
	{
		Input.PitchRad=(WantPitch-Pitch)*2.47*DeltaSeconds;
		Input.RollRad=(WantRoll-Roll)*2.16*DeltaSeconds;
	}
	Ship->Script=Input;
	auto Data=MakeShared<FJsonObject>();
	Data->SetNumberField(TEXT("phase"),PhaseNumber);
	Data->SetNumberField(TEXT("time_s"),T);
	Data->SetNumberField(TEXT("frame_ms"),DeltaSeconds*1000.);
	Data->SetNumberField(TEXT("scan_ms"),ProbeMs);
	Data->SetNumberField(TEXT("altitude_m"),Height);
	Data->SetNumberField(TEXT("speed_mps"),Speed);
	Data->SetNumberField(TEXT("climb_mps"),Rate);
	Data->SetNumberField(TEXT("pitch_deg"),FMath::RadiansToDegrees(Pitch));
	Data->SetNumberField(TEXT("bank_deg"),FMath::RadiansToDegrees(Roll));
	Data->SetBoolField(TEXT("live"),Curve.Live);
	Data->SetNumberField(TEXT("warning"),static_cast<int32>(Curve.Warning));
	if (Curve.Live)
	{
		Data->SetNumberField(TEXT("low_m"),Curve.MinimumM);
		Data->SetNumberField(TEXT("buffer_m"),Curve.MarginM);
		if (Curve.UntilSec<spaceflight::profile::Inactive)
		{
			Data->SetNumberField(TEXT("until_s"),Curve.UntilSec);
			Data->SetNumberField(TEXT("prediction_altitude_m"),Planet->HeightAboveGroundM(Ship->TerrainCrossingCm()));
		}
	}
	if (Picture)
	{
		Data->SetStringField(TEXT("image"),Picture);
		UE_LOG(LogRaiderAir,Display,TEXT("[raider-air] %s alt %.1f speed %.1f pitch %.1f bank %.1f"),
			Picture,Height,Speed,FMath::RadiansToDegrees(Pitch),FMath::RadiansToDegrees(Roll));
	}
	Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
}

#include "SpaceRaiderCourierTest.inl"
#include "SpaceRaiderEntryTest.inl"
#include "SpaceRaiderTransitTest.inl"
#include "SpaceRaiderFieldTest.inl"
#include "SpaceRaiderPortraitTest.inl"
