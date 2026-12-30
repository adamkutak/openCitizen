#include "SpaceCourierTransfer.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "SpaceAnimInstance.h"
#include "SpaceCourierRack.h"
#include "SpaceMechAudio.h"
#include "SpaceProps.h"
#include "SpaceShip.h"
#include "SpaceWyvernCabin.h"

namespace
{
	using EDelivery = wyvern::courier::Task;

	double FloorHeight(const ASpaceCharacter& By)
	{
		return By.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2.;
	}

	FQuat LevelCase(const FVector& Forward,const FVector& Up)
	{
		return FRotationMatrix::MakeFromXZ(FVector::VectorPlaneProject(Forward,Up).GetSafeNormal(),Up).ToQuat();
	}

	// Grip left and right from either end of the box. The stamped face
	// and the fasteners keep their orientation through a full pickup.
	FTransform InHands(const ASpaceCharacter& By,bool bReverse,double Step,double Moving)
	{
		using namespace wyvern::courier;
		const double Sway=Moving*FMath::Sin(Step);
		const double Bounce=Moving*FMath::Sin(2.*Step);
		const FRotator Turn(.63*Bounce,bReverse ? 180. : 0.,-.79*Sway);
		const FVector At(HoldingX+.48*Bounce,.82*Sway,HoldingZ-FloorHeight(By)+.86*Bounce);
		return FTransform(Turn,At)*By.GetActorTransform();
	}
}

TSharedPtr<FSpaceCourierRack> FSpaceCourierTransfer::Find(const ASpaceCharacter& By)
{
	const ASpaceShip* Craft = By.bAboard ? By.Ship.Get() : nullptr;
	const auto* Cabin = IsValid(Craft) ? Craft->CabinEquipment() : nullptr;
	return Cabin ? Cabin->PortableKit() : nullptr;
}

void FSpaceCourierTransfer::Remember(const ASpaceCharacter& By,const FTransform& World)
{
	Support = By.bAboard ? By.Ship.Get() : nullptr;
	Fixed = Support.IsValid() ? World.GetRelativeTransform(Support->GetActorTransform()) : World;
	Fixed.SetScale3D(FVector::OneVector);
}

FTransform FSpaceCourierTransfer::Rest() const
{
	if (const auto Carrier=Shelf.Pin()) { return Carrier->Socket(); }
	return Support.IsValid() ? Fixed*Support->GetActorTransform() : Fixed;
}

void FSpaceCourierTransfer::Start(const EStep What)
{
	Clock=0.;
	Task=What;
	Pose=wyvern::courier::Sample(What,0.);
	bMoving=false;
	bReleased=false;
}

void FSpaceCourierTransfer::Begin(ASpaceCharacter& By)
{
	if (!By.Carried || !By.Carried->IsPortableKit()) { return; }
	const auto Job=MakeShared<FSpaceCourierTransfer>();
	By.Courier=Job;
	const auto Rack=Find(By);
	if (Rack && Rack->Load()==By.Carried)
	{
		Job->Shelf=Rack;
		Job->Destination=EStep::Take;
		Job->bBackOfCase=Rack->Socket().GetRotation().GetForwardVector().Dot(By.Carried->GetActorForwardVector())<0.;
	}
	else
	{
		const FTransform Source=By.Carried->GetActorTransform();
		Job->bBackOfCase=FVector::DotProduct(Source.GetRotation().GetForwardVector(),
			Source.GetLocation()-By.GetActorLocation())<0.;
		Job->Remember(By,Source);
	}
}

void FSpaceCourierTransfer::Finish(ASpaceCharacter& By,const bool bRestore)
{
	const auto Job=By.Courier;
	if (!Job) { return; }
	const auto Rack=Job->Shelf.Pin();
	if (Rack) { Rack->SetSlide(0.); }
	if (ASpaceCrate* Box=By.Carried.Get(); IsValid(Box) && (!Rack || Rack->Load()!=Box) && !Job->bReleased)
	{
		Box->SetCarried(false);
		Box->Body()->SetPhysicsLinearVelocity(By.GetVelocity());
	}
	UE_LOG(LogTemp,Display,TEXT("[eye] crate: at most %.0f cm from their own eyes"),Job->EyeGapCm);
	if (Job->Pose.Bend>.1) { By.bEyeSpringInitialized=false; } // (the body stands up at once, so does the eye)
	By.Carried=nullptr;
	By.Courier.Reset();
	if (USpaceAnimInstance* Anim=By.Animation()) { Anim->FieldKit={}; }
	if (bRestore) { By.Hold(By.ItemBeforeCarrying); }
}

bool FSpaceCourierTransfer::DropPoint(ASpaceCharacter& By)
{
	using namespace wyvern::courier;
	const FVector Up=By.GetActorUpVector();
	const FVector Forward=By.GetActorForwardVector();
	const FVector Hand=By.GetActorLocation()+Forward*BendStandX+Up*12.;
	const FQuat Turn=LevelCase(bBackOfCase ? -Forward : Forward,Up);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(CourierDrop),false,&By);
	Query.AddIgnoredActor(By.Carried.Get());
	FHitResult Hit;
	const FCollisionShape Shape=FCollisionShape::MakeBox(FVector(Depth*.5,Width*.5,Height*.5));
	if (!By.GetWorld()->SweepSingleByChannel(Hit,Hand,Hand-Up*115.,Turn,ECC_Visibility,Shape,Query)
		|| Hit.bStartPenetrating || Hit.ImpactNormal.Dot(Up)<.74 || Hit.GetActor()==&By) { return false; }
	const FVector Spot=Hit.Location+Up*.86;
	Remember(By,FTransform(Turn,Spot));
	FloorBend=FMath::Clamp((94.-(Spot-By.GetActorLocation()).Dot(Up)-FloorHeight(By))/(94.-Height*.5),0.,1.);
	return true;
}

FString FSpaceCourierTransfer::Prompt(const ASpaceCharacter& By) const
{
	switch (Task)
	{
	case EStep::Take: return TEXT("Taking field kit");
	case EStep::Secure: return TEXT("Securing field kit");
	case EStep::Lift: return TEXT("Lifting crate");
	case EStep::Lower: return TEXT("Setting crate down");
	case EStep::Approach: return Destination==EStep::Secure ? TEXT("Cancel stow") : TEXT("Cancel pickup");
	default: break;
	}
	const auto Rack=Find(By);
	if (Rack && Rack->Aimed(By))
	{
		return Rack->Load() ? TEXT("Case lock occupied") : TEXT("Secure crate on shelf");
	}
	return TEXT("Put down crate");
}

void FSpaceCourierTransfer::Use(ASpaceCharacter& By,const bool bPush)
{
	const auto Job=By.Courier;
	if (!Job) { return; }
	if (Job->Task==EStep::Approach)
	{
		if (Job->Destination==EStep::Secure) { Job->Shelf.Reset(); Job->Start(EStep::Holding); }
		else { Finish(By,true); }
		return;
	}
	if (Job->Task!=EStep::Holding)
	{
		if (Job->Task==EStep::Lift) { Job->bQueuedUse=true; }
		return;
	}
	if (bPush)
	{
		ASpaceCrate* Box=By.Carried;
		Finish(By,true);
		if (IsValid(Box)) { Box->Body()->SetPhysicsLinearVelocity(By.GetVelocity()+By.InteractionAim()*450.); }
		return;
	}
	const auto Rack=Find(By);
	if (Rack && Rack->Aimed(By))
	{
		if (Rack->Load()) { return; }
		Job->Shelf=Rack;
		Job->Start(EStep::Approach);
		Job->Destination=EStep::Secure;
		Job->Pose=wyvern::courier::Sample(EStep::Holding,0.);
		return;
	}
	Job->Shelf.Reset();
	if (Job->DropPoint(By)) { Job->Start(EStep::Lower); }
	else { By.Hear(TEXT("CARGO"),TEXT("Find a clear space to set the crate down.")); }
}

void FSpaceCourierTransfer::Input(ASpaceCharacter& By,ASpaceCharacter::FCommands& Keys,double Dt,const FVector& Up)
{
	using namespace wyvern::courier;
	const auto Job=By.Courier;
	if (!Job) { return; }
	if (!IsValid(By.Carried) || By.IsDown()) { Finish(By,true); return; }
	if (Job->Task==EStep::Holding)
	{
		if (Job->bQueuedUse) { Job->bQueuedUse=false; Keys.bUse=true; }
		return;
	}
	const auto Next=Job->Task==EStep::Approach ? Job->Destination : Job->Task;
	const bool bDesk=IsRack(Next);
	const auto Rack=Job->Shelf.Pin();
	if (bDesk && (!Rack || !Rack->Valid() || !By.bAboard))
	{
		if (Next==EStep::Secure && !Job->bReleased) { Job->Shelf.Reset(); Job->Start(EStep::Holding); }
		else { Finish(By,true); }
		return;
	}

	Job->Clock+=Advance(Dt);
	const bool bApproach=Job->Task==EStep::Approach;
	if (!bApproach)
	{
		Job->Pose=Sample(Next,Job->Clock);
		Job->Pose.Bend*=Job->FloorBend;
	}
	const FTransform Rest=Job->Rest();
	const FVector Here=By.GetActorLocation();
	const FVector Facing=PlanetUnreal::Direction(By.Heading);
	const FVector Side=FVector::CrossProduct(Up,Facing).GetSafeNormal();
	FVector Want=Rest.GetRotation().GetForwardVector();
	if (!bDesk && Job->bBackOfCase) { Want=-Want; }
	Want=FVector::VectorPlaneProject(Want,Up).GetSafeNormal(UE_SMALL_NUMBER,Facing);

	const double Y=bApproach ? (Next==EStep::Take ? ReachStandY : DeckStandY) : Job->Pose.StandY;
	const FVector Goal=bDesk ? By.Ship->FromShipM(FVector(RackX,Y,0.)*.01) : Rest.GetLocation()-Want*BendStandX;
	const FVector Residual=FVector::VectorPlaneProject(Goal-Here,Up);
	const double Distance=Residual.Size();
	const double Yaw=FMath::Atan2(Want.Dot(Side),Want.Dot(Facing));
	Keys.bJump=false;
	Keys.YawRad=FMath::Clamp(Yaw,-Dt*3.8,Dt*3.8);
	if (bApproach)
	{
		// Guide the gaze from the toe of the case toward the handles,
		// leaving the player looking over the cargo after the pickup.
		const double Down=bDesk ? -.177 : -.825;
		Keys.PitchRad=FMath::Clamp(Down-By.PitchRad,-Dt*2.,Dt*2.);
	}
	else if (Next==EStep::Lift)
	{
		const double Target=-.825+.635*Ease(.39,.84,Job->Clock/Seconds(Next));
		Keys.PitchRad=FMath::Clamp(Target-By.PitchRad,-Dt*2.6,Dt*2.6);
	}
	const bool bMoving=bApproach || bDesk;
	const double Gain=bMoving && Distance>.7 ? 1./FMath::Max(110.*FMath::Max(Dt,.067),Distance) : 0.;
	Keys.Forward=Residual.Dot(Facing)*Gain;
	Keys.Right=Residual.Dot(Side)*Gain;
	if (bApproach && Distance<4.5 && FMath::Abs(Yaw)<.085
		&& By.GetActorForwardVector().Dot(Want)>.97)
	{
		if (Next==EStep::Lift)
		{
			// The top crate of a stack needs a shallower bend.
			const double High=(Rest.GetLocation()-Here).Dot(Up)+FloorHeight(By);
			Job->FloorBend=FMath::Clamp((94.-High)/(94.-Height*.5),0.,1.);
		}
		Job->Start(Next);
	}
	else if (bApproach && (Job->Clock>2.3 || Distance>277.))
	{
		Use(By,false);
		By.Hear(TEXT("CARGO"),TEXT("Move closer and leave room for both handles."));
	}
}

void FSpaceCourierTransfer::Animate(ASpaceCharacter& By,double Dt)
{
	using namespace wyvern::courier;
	const auto Job=By.Courier;
	if (!Job || !IsValid(By.Carried)) { return; }
	auto& Box=*By.Carried;
	const auto Step=Job->Task;
	const bool bHolding=Step==EStep::Holding || (Step==EStep::Approach && Job->Destination==EStep::Secure);
	const double Speed=FMath::Clamp(FVector::VectorPlaneProject(By.GetVelocity(),By.GetActorUpVector()).Size()/110.,0.,1.);
	Job->Stride+=Dt*Speed*6.34;
	const auto Carry=InHands(By,Job->bBackOfCase,Job->Stride,bHolding ? Speed : 0.);
	if (bHolding)
	{
		if (Box.GetAttachParentActor()!=&By)
		{
			Box.AttachToActor(&By,FAttachmentTransformRules::KeepWorldTransform);
		}
		Box.SetActorLocationAndRotation(Carry.GetLocation(),Carry.GetRotation());
		return;
	}
	if (Step==EStep::Approach) { return; }
	const auto Rack=Job->Shelf.Pin();
	const auto& P=Job->Pose;
	const bool bPickup=Step==EStep::Take || Step==EStep::Lift;
	if (Rack) { Rack->SetSlide(P.Slide); }
	if (bPickup && !Job->bMoving && P.Grip>=.999)
	{
		if (Rack) { Rack->Release(); }
		else { Box.AttachToActor(&By,FAttachmentTransformRules::KeepWorldTransform); }
		Job->bMoving=true;
		SpaceMechAudio::PlayOneShot(By.GetWorld(),ESpaceMechSound::ElevatorLatch,Box.GetActorLocation(),.28f,1.39f);
	}
	if ((!bPickup || Job->bMoving) && !Job->bReleased)
	{
		// CharacterMovement runs after the interaction tick. While the
		// load is still over the tray, keep it in the ship frame so a
		// forward footfall cannot carry it through the back of the shelf.
		if (Rack)
		{
			AActor* Basis=P.FromRest>=.999 ? static_cast<AActor*>(&By) : static_cast<AActor*>(By.Ship.Get());
			if (Basis && Box.GetAttachParentActor()!=Basis)
			{
				Box.AttachToActor(Basis,FAttachmentTransformRules::KeepWorldTransform);
			}
		}
		const auto At=Job->Rest();
		const FVector Up=By.GetActorUpVector();
		const FVector Shift=Carry.GetLocation()-At.GetLocation();
		const double Rise=Shift.Dot(Up);
		const FVector Position=At.GetLocation()+FVector::VectorPlaneProject(Shift,Up)*P.FromRest+Up*(Rise*P.HeightMix+P.LiftCm);
		const FQuat Home=Rack && Job->bBackOfCase ? At.GetRotation()*FQuat(FVector::UpVector,UE_PI) : At.GetRotation();
		const auto Turn=FQuat::Slerp(Home,Carry.GetRotation(),P.FromRest).GetNormalized();
		Box.SetActorLocationAndRotation(Position,Turn);
		if (!bPickup && P.Grip<.999)
		{
			if (Rack)
			{
				if (!Rack->Secure(Box))
				{
					Job->Shelf.Reset();
					Job->Start(EStep::Holding);
					return;
				}
			}
			else
			{
				Box.SetCarried(false);
				if (Job->Support.IsValid()) { Box.Body()->SetPhysicsLinearVelocity(Job->Support->Velocity()); }
			}
			Job->bReleased=true;
			SpaceMechAudio::PlayOneShot(By.GetWorld(),ESpaceMechSound::ElevatorLatch,Box.GetActorLocation(),.34f,.86f);
		}
	}
	if (Job->Clock>=Seconds(Step))
	{
		if (bPickup)
		{
			Job->Start(EStep::Holding);
			Job->Shelf.Reset();
		}
		else { Finish(By,true); }
	}
}

void FSpaceCourierTransfer::SyncPose(const ASpaceCharacter& By,USpaceAnimInstance& Anim)
{
	Anim.FieldKit={};
	const auto& Job=By.Courier;
	if (!Job || !IsValid(By.Carried)) { return; }
	const auto& Box=*By.Carried;
	const auto& P=Job->Pose;
	FVector Forward=Box.GetActorForwardVector();
	if (Forward.Dot(By.GetActorForwardVector())<0.) { Forward=-Forward; }
	Anim.FieldKit.CaseFrame=FTransform(FRotationMatrix::MakeFromXZ(Forward,Box.GetActorUpVector()).ToQuat(),Box.GetActorLocation());
	if (Box.GetAttachParentActor()==&By)
	{
		// CharacterMovement can advance between the input and animation
		// ticks. A frame attached to the player preserves both contacts.
		Anim.FieldKit.CaseFrame=Anim.FieldKit.CaseFrame.GetRelativeTransform(By.GetActorTransform());
		Anim.FieldKit.RelativeToPlayer=true;
	}
	Anim.FieldKit.Reach=P.Reach;
	Anim.FieldKit.Grip=P.Grip;
	Anim.FieldKit.Bend=P.Bend;
	Anim.FieldKit.Active=true;
}
