#include "SpaceDailyTake.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PhysicsEngine/BodySetup.h"
#include "SpaceCharacter.h"
#include "SpaceReviewCamera.h"
#include "SpaceSite.h"

namespace
{
	/** From, To: how far up the run they go, cm from its middle; Side: across it; Later: seconds. The feet of the flight are towards the camera. */
	struct FClimber { const TCHAR* Role; double From, To, Side, Aslant, Speed, Later; };
	const FClimber Wide[] = {
		{TEXT("colonist"), -760., 560., -255., 0., 128., .2},
		{TEXT("trader"), 560., -760., -165., 0., 124., .4},
		{TEXT("mechanic"), -860., 560., -75., 0., 410., 3.4},  // (running, as whoever flees does: so they were found in the stairs up to the knee)
		{TEXT("colonist"), -760., 560., 70., 190., 118., .9},  // (across it, so that each foot has another part of a tread)
		{TEXT("trader"), 560., -860., 110., 0., 410., 11.},
		{TEXT("mechanic"), 560., -760., 265., 0., 132., 1.6},
	};

	/** -StairsHigh: the terrace flight of Mos Karran, its first step 25 cm high and the others 22, on treads of 25. */
	bool High() { static const bool bHigh = FParse::Param(FCommandLine::Get(), TEXT("StairsHigh")); return bHigh; }
	const FClimber Steep[] = {
		{TEXT("colonist"), -470., 186., -44., 0., 112., .4},
		{TEXT("trader"), 186., -470., 62., 0., 108., 2.},
		{TEXT("mechanic"), -640., 60., -44., 0., 118., 7.}, // (up to a step below the first one)
	};
	TConstArrayView<FClimber> Climbers() { return High() ? TConstArrayView<FClimber>(Steep) : TConstArrayView<FClimber>(Wide); }

	/** Where they are off to. -StairsStop: three of them stop on the sixth step and stay, right before the next one and in the middle of it, to see how feet stand on steps. */
	double Goal(const int32 Cast)
	{
		static const bool bStop = FParse::Param(FCommandLine::Get(), TEXT("StairsStop"));
		const double To = Climbers()[Cast].To;
		return !bStop || High() ? To : Cast == 0 ? -284. : Cast == 3 || Cast == 5 ? -300. : To;
	}

	/** How high the flight is there: ten steps of 20 cm on 40, a landing, and ten more (groundworks_kit.py). */
	double Tread(const double X)
	{
		if (High()) { const double On = FMath::Clamp(FMath::FloorToDouble((X+203.)/25.)+1., 0., 16.); return On > 0. ? 2.+22.5*On : 0.; }
		const auto Steps = [](const double In) { return 20.*FMath::Clamp(FMath::FloorToDouble(In/40.)+1., 0., 10.); };
		return X < 120. ? Steps(X+520.) : 200.+Steps(X-120.);
	}
}

bool FSpaceDailyTake::OnStairs() const
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("OnStairs"));
	return bOn && Stage == 775;
}

void FSpaceDailyTake::BeginStairs(ASpaceSite& Site)
{
	AActor* Stand = Set.Get();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, High() ? TEXT("/Game/Art/Modular/shanty_v2/SM_sh2_stair_terrace_flight_4m.SM_sh2_stair_terrace_flight_4m")
		: TEXT("/Game/Art/Modular/groundworks_kit/SM_gw_concrete_grand_stairs_8m.SM_gw_concrete_grand_stairs_8m"));
	if (!Stand || !Mesh) { UE_LOG(LogTemp, Error, TEXT("[stairs] the wide steps are not in this game")); return; }
	const FVector Up = Base.GetUnitAxis(EAxis::Z);
	// (X from here on is up the flight, away from the camera. A little above the paving, or the two flicker.)
	Base = FTransform(FRotationMatrix::MakeFromXZ(-Base.GetUnitAxis(EAxis::X), Up).ToQuat(), Base.GetLocation()+Up*2.);
	UStaticMeshComponent* Flight = NewObject<UStaticMeshComponent>(Stand);
	Flight->SetMobility(EComponentMobility::Movable);
	Flight->SetStaticMesh(Mesh);
	if (UBodySetup* Body = Mesh->GetBodySetup(); High() && Body)
	{
		// (Nobody found a tread on the steep flight: what is solid of it seems to be a plain hull, not its steps. For this film, the steps as they are drawn.)
		UE_LOG(LogTemp, Display, TEXT("[stairs] the flight's body: %d simple shapes, %d meshes, flag %d"), Body->AggGeom.GetElementCount(), Body->TriMeshGeometries.Num(), int32(Body->CollisionTraceFlag.GetValue()));
		Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
	}
	Flight->SetupAttachment(Stand->GetRootComponent());
	Flight->SetCollisionProfileName(TEXT("BlockAll"));
	Flight->RegisterComponent();
	Flight->SetWorldTransform(High() ? FTransform(FRotator(0., 90., 0.))*Base : Base); // (that one rises along its own -Y)
	UWorld* World = Site.GetWorld();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	for (int32 I = 0; I < Climbers().Num(); ++I)
	{
		const FClimber& Each = Climbers()[I];
		const FVector At = Base.TransformPosition(FVector(Each.From, Each.Side, Tread(Each.From)+3.)), Face = Base.TransformVectorNoScale(FVector(Each.To > Each.From ? 1. : -1., 0., 0.));
		ASpaceNpc* Person = World->SpawnActor<ASpaceNpc>(ASpaceNpc::StaticClass(), At, Face.Rotation(), Params);
		if (!Person) { continue; }
		Person->SetActorTickEnabled(false);
		Person->Site = &Site;
		const uint32 Seed = 7717u+static_cast<uint32>(I)*613u;
		Person->Stand(Each.Role, Seed, At, Face, Up, Site.PlaceIndex(), true, Seed);
		Person->BodyMesh()->RemoveTickPrerequisiteActor(Person);
		if (AGameModeBase* Director = World->GetAuthGameMode()) { Person->BodyMesh()->AddTickPrerequisiteActor(Director); }
		Person->SetNearFaceSlotIndex(Company.Num());
		Person->ReadyForCloseup(true);
		FPlayer& Player = Company.AddDefaulted_GetRef();
		Player.Who = Person; Player.Cast = I;
	}
	Csv = TEXT("time,who,x,y,z,tread,ball_l,ball_r\n");
}

void FSpaceDailyTake::StepStairs(ASpaceSite& Site, ASpaceCharacter& Walker, ACameraActor& Camera, const double Time, const double Dt, const double Duration)
{
	const FVector Up = Base.GetUnitAxis(EAxis::Z);
	for (FPlayer& Player : Company)
	{
		ASpaceNpc* Person = Player.Who.Get();
		if (!Person) { continue; }
		const FClimber& Each = Climbers()[Player.Cast];
		Person->NearCm = 320.;
		if (!Player.bPlaced)
		{
			FVector Ground = Person->FloorAt;
			Person->FloorUnder(Person->FloorAt, Ground);
			Person->Place(Ground, Person->Facing);
			Player.bPlaced = true;
		}
		if (!Person->HasAppearance() && Person->ReadyForCloseup(true)) { Person->BuildAppearance(); }
		if (!Person->HasAppearance()) { continue; }
		double Goes = 0.;
		FVector Look = Person->Facing;
		Person->bSoftSteps = true;
		if (Time > Each.Later && !Player.bSent)
		{
			// (By the way anybody is sent: its points on the floor that is found for them.)
			Player.bSent = true;
			for (const double Part : {.5, 1.})
			{
				const double X = FMath::Lerp(Each.From, Goal(Player.Cast), Part);
				const FVector At = Base.TransformPosition(FVector(X, Each.Side+Each.Aslant*Part, Tread(X)));
				FVector Ground;
				Person->Way.Add(Person->FloorUnder(At, Ground) ? Ground : At);
			}
		}
		if (!Person->Way.IsEmpty())
		{
			Goes = Each.Speed*(Each.Speed < 200. ? Person->GetActorScale3D().X : 1.);
			if (Person->FollowRoute(Goes, Dt)) { Look = Person->MoveDir; } else { Goes = 0.; }
		}
		Person->Present(Dt, Goes, Goes > 0. ? Person->MoveDir : FVector::ZeroVector, Look, false);
		// (Their feet as they came out of the last frame.)
		const FVector Is = Base.InverseTransformPosition(Person->FloorAt);
		const double Here = Tread(Is.X);
		double Ball[2];
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector Foot = Base.InverseTransformPosition(Person->BodyMesh()->GetSocketLocation(Side ? TEXT("ball_r") : TEXT("ball_l")));
			Ball[Side] = Foot.Z-Tread(Foot.X);
			Deepest = FMath::Min(Deepest, Ball[Side]);
			SunkFor += Ball[Side] < -5. ? Dt : 0.;
		}
		// (One riser either way: the middle of them passes the edge before the foot does.)
		OffFor += FMath::Abs(Is.Z-Here) > 24. ? Dt : 0.;
		Csv += FString::Printf(TEXT("%.3f,%d,%.1f,%.1f,%.1f,%.0f,%.1f,%.1f\n"), Time, Player.Cast, Is.X, Is.Y, Is.Z, Here, Ball[0], Ball[1]);
		++Rows;
	}
	Walker.GetRootComponent()->SetHiddenInGame(true, true);
	SpaceReviewCamera::Track(Camera, Walker, [Frame=Base, bSecond=Time > .5*Duration](ACameraActor& Lens, ASpaceCharacter&)
	{
		// From before the lowest step, and then from over the side wall, where one sees the treads and the feet on them.
		const FVector Eye = High() ? (bSecond ? FVector(-120., -520., 330.) : FVector(-640., 190., 180.)) : bSecond ? FVector(-330., -590., 430.) : FVector(-1010., -150., 185.);
		const FVector To = High() ? FVector(-20., 0., 190.) : bSecond ? FVector(-250., -60., 120.) : FVector(-250., 0., 150.);
		const FVector At = Frame.TransformPosition(Eye);
		Lens.SetActorLocationAndRotation(At, FRotationMatrix::MakeFromXZ(Frame.TransformPosition(To)-At, Frame.GetUnitAxis(EAxis::Z)).ToQuat());
		Lens.GetCameraComponent()->SetFieldOfView(64.f);
	});
}

bool FSpaceDailyTake::FinishStairs(FString& Note) const
{
	int32 There = 0;
	for (const FPlayer& Player : Company)
	{
		const ASpaceNpc* Person = Player.Who.Get();
		There += Person && FMath::Abs(Base.InverseTransformPosition(Person->FloorAt).X-Goal(Player.Cast)) < 120.;
	}
	Note = FString::Printf(TEXT("stairs: people=%d rows=%d arrived=%d deepest foot %.1f cm, %.1f s of a foot more than 5 cm in a tread, %.1f s with no tread under them"), Company.Num(), Rows, There, Deepest, SunkFor, OffFor);
	UE_LOG(LogTemp, Display, TEXT("[stairs] %s"), *Note);
	return Rows > 200 && There == Company.Num() && OffFor < .3;
}
