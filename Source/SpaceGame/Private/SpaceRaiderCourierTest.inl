// -RaiderCourierTest records a complete trip down the ramp and back
// with the same loose kit. Ordinary F presses, character movement and
// physics do the transfers. The last leg checks the mount during a bank.
void ASpaceGameMode::TickRaiderCourierTest(const float DeltaSeconds)
{
	using namespace wyvern::courier;
	FRaiderAirRun& Run=*RaiderAirRun;
	auto* PC=GetWorld()->GetFirstPlayerController();
	const auto Next=[this,&Run]()
	{
		++TestPhase;
		TestNote=0;
		Run.Timer=0.;
		Run.ClickedSec=-1.;
	};
	if (TestPhase==0)
	{
		if (!StandingReady(DeltaSeconds,TEXT("raider-courier"))) { return; }
		if (!Outpost || Outpost->Pads().IsEmpty() || !SpaceShips::Has(TEXT("wyvern_v7")))
		{
			Run.Check(false,TEXT("berth and Wyvern available"));
			Run.Next(*Camera);
			return;
		}
		if (Ship->Class().Id!=TEXT("wyvern_v7")) { Ship->SetClass(TEXT("wyvern_v7")); }
		Ship->ParkOnPad(Planet,Outpost->Pads()[0]);
		Ship->SnapParts(1.,1.);
		Ship->SetLightChannel(ASpaceShip::ELightChannel::Cabin,1);
		Ship->Script=ASpaceShip::FCommands();
		Walker->SetShip(Ship);
		Walker->SetFirstPerson(true);
		Walker->PlaceOnFloor(Planet,Ship->FromShipM(FVector(-3.22,.19,.02)),-Ship->GetActorRightVector());
		PC->SetViewTarget(Walker);
		if (AHUD* Overlay=PC->GetHUD()) { Overlay->bShowHUD=false; }
		Run.FieldCm=Outpost->Pads()[0].CentreCm;
		Run.Vertical=Outpost->Pads()[0].Up;
		Next();
		return;
	}

	const auto* Cabin=Ship->CabinEquipment();
	const auto Rack=Cabin ? Cabin->PortableKit() : nullptr;
	const double T=Run.Timer;
	if (TestPhase==1 && T<1.) { return; }
	if (TestPhase==1 && Rack && Rack->Load()) { Run.Portable=Rack->Load(); }
	auto* Box=Run.Portable.Get();
	const auto* Anim=Walker->Animation();
	const auto* Body=Walker->GetMesh();
	const auto* Job=Walker->KitTransfer();
	const auto Stage=Job ? Job->Step() : Task::Approach;
	if (Job) { Run.MaxEyeCm=FMath::Max(Run.MaxEyeCm,Job->EyeGapCm); }
	const double Part=Job && Seconds(Stage)>0. ? Job->Elapsed()/Seconds(Stage) : 0.;
	const FVector PersonM=Ship->ToShipM(Walker->GetActorLocation());
	if (!Rack || !Rack->Valid() || !Body || !Anim || !Box || !Box->IsPortableKit() || T>20.)
	{
		Run.Check(false,FString::Printf(TEXT("kit run phase %d time %.2f, rack %d mesh %d, person %.2f %.2f, prompt '%s'"),
			TestPhase,T,Rack.IsValid(),Box && Box->IsPortableKit(),PersonM.X,PersonM.Y,*Walker->FocusPrompt()));
		Run.Next(*Camera);
		return;
	}
	const bool bSecured=Box==Rack->Load();
	const FVector Local=Ship->ToShipM(Box->GetActorLocation());
	const double Toe=Ship->RampFootM().X;
	const double Bottom=(Box->GetActorLocation()-Run.FieldCm).Dot(Run.Vertical)-Height*.5;
	const double Error=bSecured ? FVector::Distance(Rack->Socket().GetLocation(),Box->GetActorLocation()) : 0.;
	Run.MaxDrawerCm=FMath::Max(Run.MaxDrawerCm,Error);
	const int32 PhaseNumber=TestPhase;
	const TCHAR* Picture=nullptr;
	const auto Shot=[&Run,&Picture](const TCHAR* Stem)
	{
		const FString File=FString(Stem)+TEXT(".png");
		if (Picture || FScreenshotRequest::IsScreenshotRequested() || Run.Images.Contains(File)) { return; }
		Picture=Stem;
		Run.Images.Add(File);
		FScreenshotRequest::RequestScreenshot(Run.Directory/File,false,false);
	};
	const auto See=[this,PC](const FVector& CameraM,const FVector& AtM)
	{
		if (PC->GetViewTarget()!=Camera)
		{
			Walker->SetFirstPerson(false);
			PC->SetViewTarget(Camera);
			Camera->GetCameraComponent()->SetFieldOfView(84.f);
		}
		const FVector Place=Ship->FromShipM(CameraM);
		Camera->SetActorLocationAndRotation(Place,FRotationMatrix::MakeFromXZ(
			Ship->FromShipM(AtM)-Place,Ship->GetActorUpVector()).ToQuat());
	};
	const auto Eyes=[this,PC]()
	{
		if (PC->GetViewTarget()!=Walker) { Walker->SetFirstPerson(true); PC->SetViewTarget(Walker); }
	};
	ASpaceCharacter::FCommands Walk;
	ASpaceShip::FCommands Fly;
	const auto Aim=[this,&Walk,DeltaSeconds](const FVector& Target)
	{
		const auto Home=Ship->GetActorQuat();
		const FVector Now=Home.UnrotateVector(Walker->LookDirection());
		const FVector Want=Home.UnrotateVector(Target-Walker->InteractionHeadCm()).GetSafeNormal();
		const double Turn=FMath::FindDeltaAngleRadians(FMath::Atan2(Now.Y,Now.X),FMath::Atan2(Want.Y,Want.X));
		Walk.YawRad=FMath::Clamp(Turn,-3.1*DeltaSeconds,3.1*DeltaSeconds);
		Walk.PitchRad=FMath::Clamp(FMath::Asin(FMath::Clamp(Want.Z,-1.,1.))-FMath::Asin(FMath::Clamp(Now.Z,-1.,1.)),
			-2.37*DeltaSeconds,2.37*DeltaSeconds);
		return FMath::Abs(Turn)<.16;
	};
	const auto WalkAlong=[this,&Walk,&Aim,PersonM](double Sign,double EndX,double TrackY)
	{
		const double Distance=Sign*(EndX-PersonM.X);
		const FVector Goal=Walker->InteractionHeadCm()+Ship->GetActorForwardVector()*(Sign*214.)-Ship->GetActorUpVector()*32.;
		if (Aim(Goal))
		{
			Walk.Forward=FMath::Clamp(Distance*3.2,0.,1.);
			Walk.Right=FMath::Clamp((TrackY-PersonM.Y)*Sign*3.1,-.6,.6);
		}
		return Distance<.045 && FMath::Abs(PersonM.Y-TrackY)<.064;
	};

	const auto& Grasp=Anim->FieldKit;
	double Worst=0.;
	double Radial=0.;
	if (Grasp.Active && Grasp.Grip>.98 && !Ship->HasPilot())
	{
		const FVector Front = Box->GetActorForwardVector().Dot(Walker->GetActorForwardVector())<0.
			? -Box->GetActorForwardVector() : Box->GetActorForwardVector();
		const FTransform Frame(FRotationMatrix::MakeFromXZ(Front,Box->GetActorUpVector()).ToQuat(),Box->GetActorLocation());
		for (const bool RightHand : {false,true})
		{
			const double Side=RightHand ? 1. : -1.;
			const FVector Anchor(0.,Side*RailY,RailZ);
			const auto Finger=[Frame,Anchor,Body](FName Name)
			{
				return Frame.InverseTransformPositionNoScale(Body->GetSocketLocation(Name))-Anchor;
			};
			const FVector Joint=Finger(RightHand ? TEXT("middle_01_r") : TEXT("middle_01_l"));
			const FVector Bend=Finger(RightHand ? TEXT("middle_02_r") : TEXT("middle_02_l"));
			Worst=FMath::Max(Worst,(Joint-FVector(0.,2.94*Side,.91)).Size());
			Radial=FMath::Max(Radial,FMath::Sqrt(Bend.Y*Bend.Y+Bend.Z*Bend.Z));
		}
		Run.MaxJointCm=FMath::Max(Worst,Run.MaxJointCm);
		Run.GripTotalCm+=Worst;
		++Run.GripReadings;
		Run.bSawGrip |= Stage==Task::Holding && Worst<3. && Radial<5.;
		Run.bSawBend |= Grasp.Bend>.76 && Worst<6.;
		Run.bSawSocket |= Stage==Task::Secure && Part>.53 && Worst<6.;
		// Measure both transfers separately. A large sample of clean
		// carry frames must not hide a missed grip high over the shelf.
		if (Stage==Task::Take)
		{
			Run.PickupErrorCm=FMath::Max(Run.PickupErrorCm,Worst);
			++Run.PickupFrames;
		}
		if (Stage==Task::Secure)
		{
			Run.ReturnErrorCm=FMath::Max(Run.ReturnErrorCm,Worst);
			++Run.ReturnFrames;
		}
	}


	switch (TestPhase)
	{
	case 1:
		Aim(Box->GetActorLocation());
		if (T>1.5) { Shot(TEXT("01_lock")); }
		if (T>2.)
		{
			Run.StartingKg=Cabin->FreightKg();
			Run.Check(bSecured && !Box->Body()->IsSimulatingPhysics() && Error<.01 && Walker->IsAboard(),
				TEXT("portable kit in its own rail lock"));
			Run.Check(Walker->FocusPrompt().Contains(TEXT("Take field kit")),FString::Printf(TEXT("F at '%s'"),*Walker->FocusPrompt()));
			Walk.bUse=true;
			Next();
		}
		break;
	case 2:
		See(FVector(-2.12,.052,1.57),FVector(-3.17,-.29,1.35));
		if (Stage==Task::Take)
		{
			if (Part>.208) { Shot(TEXT("02_rollers")); }
			if (Part>.343) { Shot(TEXT("03_contact")); }
			if (Part>.652) { Shot(TEXT("04_lift")); }
		}
		if (Stage==Task::Holding)
		{
			Run.Check(!Rack->Load() && Walker->CarriedCrate()==Box && Rack->Position()==0.,TEXT("kit lifted clear and drawer retracted"));
			Next();
		}
		break;
	case 3:
		Eyes();
		Aim(Box->GetActorLocation()+Ship->GetActorUpVector()*11.);
		if (T>.78) { Shot(TEXT("05_hands")); }
		if (T>1.2) { Next(); }
		break;
	case 4:
		if (PersonM.X>-7.)
		{
			See(FVector(PersonM.X-1.51,.41,1.47),FVector(PersonM.X-.20,.0,1.26));
			if (PersonM.X<-4.93) { Shot(TEXT("06_crossing")); }
		}
		else
		{
			See(FVector(Toe-2.17,-1.91,.45),FVector(PersonM.X,.0,PersonM.Z+.18));
			if (PersonM.X<Toe+2.) { Shot(TEXT("07_ramp")); }
		}
		if (WalkAlong(-1.,Toe-1.64,0.))
		{
			Run.Check(Stage==Task::Holding && Walker->CarriedCrate()==Box && !Walker->IsAboard(),TEXT("walked the kit onto the apron"));
			Next();
		}
		break;
	case 5:
		See(FVector(Toe-2.72,-1.42,-.68),FVector(Toe-1.97,.0,-.62));
		if (T>.62 && TestNote==0)
		{
			Run.Check(Walker->FocusPrompt()==TEXT("Put down crate"),TEXT("F to set down"));
			Walk.bUse=true;
			++TestNote;
		}
		if (Stage==Task::Lower && Part>.595) { Shot(TEXT("08_lower")); }
		if (T>2.05 && !Walker->IsCarrying())
		{
			Shot(TEXT("09_pad"));
			Run.Check(Box->Body()->IsSimulatingPhysics() && !bSecured && FMath::Abs(Bottom)<6.,
				FString::Printf(TEXT("rested on pad, base %.1f cm above deck"),Bottom));
			Next();
		}
		break;
	case 6:
		Eyes();
		Aim(Box->GetActorLocation());
		if (T>1.03 && Walker->IsFocusingOn(Box))
		{
			Run.Check(Walker->FocusPrompt().Contains(TEXT("Pick up crate")),TEXT("F to retrieve the same case"));
			Walk.bUse=true;
			Next();
		}
		break;
	case 7:
		See(FVector(Toe-2.81,1.48,-.31),FVector(Toe-1.90,.0,-.57));
		if (Stage==Task::Lift && Part>.405) { Shot(TEXT("10_pickup")); }
		if (Stage==Task::Lift && Part>.697) { Shot(TEXT("11_rising")); }
		if (Stage==Task::Holding)
		{
			Run.Check(Walker->CarriedCrate()==Box && !Box->Body()->IsSimulatingPhysics(),TEXT("lifted kit under both rails"));
			Next();
		}
		break;
	case 8:
		if (PersonM.X<-7.35)
		{
			See(FVector(Toe-2.7,2.,.22),PersonM+FVector(.0,.0,.27));
			if (PersonM.X>Toe+1.2) { Shot(TEXT("12_boarding")); }
		}
		else { Eyes(); }
		if (WalkAlong(1.,RackX*.01,.165))
		{
			Run.Check(Stage==Task::Holding && Walker->IsAboard(),TEXT("brought kit aboard through the open ramp"));
			Next();
		}
		break;
	case 9:
		Eyes();
		Aim(Ship->FromShipM(FVector(RackX,DrawerY,DrawerZ+3.)*.01));
		if (T>1.05 && Rack->Aimed(*Walker))
		{
			Run.Check(Walker->FocusPrompt()==TEXT("Secure crate on shelf"),TEXT("F to secure"));
			Walk.bUse=true;
			Next();
		}
		break;
	case 10:
		See(FVector(-4.14,.31,1.59),FVector(-3.11,-.34,1.39));
		if (Stage==Task::Secure && Part>.363) { Shot(TEXT("13_return")); }
		if (Stage==Task::Secure && Part>.673) { Shot(TEXT("14_clips")); }
		if (!Walker->IsCarrying() && T>1.)
		{
			Run.Check(bSecured && Error<.1 && !Box->Body()->IsSimulatingPhysics(),TEXT("same kit secured, no loose body"));
			Run.Check(FMath::Abs(Run.StartingKg-Cabin->FreightKg())<.01,TEXT("bulk freight unchanged"));
			Run.Check(Run.MaxEyeCm>0. && Run.MaxEyeCm<12.,FString::Printf(TEXT("the view stays with the bearer's own eyes, at most %.1f cm off"),Run.MaxEyeCm));
			const double Average=Run.GripTotalCm/FMath::Max(1,Run.GripReadings);
			Run.Check(Run.bSawGrip && Run.bSawBend && Run.bSawSocket && Run.GripReadings>20 && Average<4.7,
				FString::Printf(TEXT("rail contact carry %d bend %d lock %d, %d frames mean %.2f cm peak %.2f cm"),
					Run.bSawGrip,Run.bSawBend,Run.bSawSocket,Run.GripReadings,Average,Run.MaxJointCm));
			Run.Check(Run.PickupFrames>5 && Run.ReturnFrames>5 && Run.PickupErrorCm<6. && Run.ReturnErrorCm<6.,
				FString::Printf(TEXT("both shelf arcs, max pickup %.2f cm (%d), return %.2f cm (%d)"),
					Run.PickupErrorCm,Run.PickupFrames,Run.ReturnErrorCm,Run.ReturnFrames));
			Next();
		}
		break;
	case 11:
		Eyes();
		Aim(Box->GetActorLocation());
		if (T>.82) { Shot(TEXT("15_ready")); }
		if (T>1.26)
		{
			Run.Check(bSecured && Rack->Position()==0.,TEXT("drawer home"));
			Ship->SeatPilot(Walker);
			Ship->SetThirdPersonCamera(true);
			PC->SetViewTarget(Ship);
			Next();
		}
		break;
	case 12:
	{
		const double Agl=Ship->AltitudeM();
		const FVector Up=Planet->UpAt(Ship->GetActorLocation());
		const double Roll=FMath::Atan2(-Ship->GetActorRightVector().Dot(Up),Ship->GetActorUpVector().Dot(Up));
		Run.WorstTiltDeg=FMath::Max(Run.WorstTiltDeg,FMath::RadiansToDegrees(Roll));
		Fly.Up=Agl<153. ? 1. : .11;
		Fly.Forward=Agl>57. ? .96 : .07;
		if (Agl>133.) { Fly.RollRad=(.66-Roll)*DeltaSeconds*2.21; }
		if (Agl>143. && Roll>.54)
		{
			Shot(TEXT("16_flight"));
			if (Run.ClickedSec<0.) { Run.ClickedSec=T; }
		}
		if (Run.ClickedSec>0. && T-Run.ClickedSec>.8)
		{
			Run.Check(bSecured && Ship->IsRampShut() && !Ship->IsLanded() && Run.WorstTiltDeg>30. && Run.MaxDrawerCm<.1,
				FString::Printf(TEXT("flight bank %.1f degrees, max carriage error %.3f cm"),Run.WorstTiltDeg,Run.MaxDrawerCm));
			Run.Next(*Camera);
		}
		break;
	}
	}
	Walker->Script=Walk;
	Ship->Script=Fly;

	auto Data=MakeShared<FJsonObject>();
	Data->SetNumberField(TEXT("phase"),PhaseNumber);
	Data->SetNumberField(TEXT("time_s"),T);
	Data->SetNumberField(TEXT("frame_ms"),DeltaSeconds*1000.);
	Data->SetStringField(TEXT("prompt"),Walker->FocusPrompt());
	Data->SetNumberField(TEXT("x_m"),PersonM.X);
	Data->SetNumberField(TEXT("y_m"),PersonM.Y);
	Data->SetNumberField(TEXT("z_m"),PersonM.Z);
	Data->SetNumberField(TEXT("kit_x_m"),Local.X);
	Data->SetNumberField(TEXT("kit_y_m"),Local.Y);
	Data->SetNumberField(TEXT("kit_z_m"),Local.Z);
	Data->SetNumberField(TEXT("step"),Job ? static_cast<int32>(Stage) : -1);
	Data->SetNumberField(TEXT("part"),Part);
	Data->SetNumberField(TEXT("slide"),Rack->Position());
	Data->SetBoolField(TEXT("secured"),bSecured);
	Data->SetBoolField(TEXT("carried"),Walker->IsCarrying());
	Data->SetNumberField(TEXT("bend"),Grasp.Bend);
	Data->SetNumberField(TEXT("grip"),Grasp.Grip);
	Data->SetNumberField(TEXT("knuckle_error_cm"),Worst);
	Data->SetNumberField(TEXT("reach"),Grasp.Reach);
	Data->SetNumberField(TEXT("load_forward_cm"),(Box->GetActorLocation()-Walker->GetActorLocation()).Dot(Walker->GetActorForwardVector()));
	Data->SetBoolField(TEXT("in_hand_frame"),Grasp.RelativeToPlayer);
	Data->SetNumberField(TEXT("middle_joint_radius_cm"),Radial);
	Data->SetNumberField(TEXT("carriage_error_cm"),Error);
	if (Picture)
	{
		Data->SetStringField(TEXT("image"),Picture);
		UE_LOG(LogRaiderAir,Display,TEXT("[raider-air] %s shelf %.2f grip %.2f bend %.2f joint %.1fcm"),
			Picture,Rack->Position(),Grasp.Grip,Grasp.Bend,Worst);
	}
	Run.Samples.Add(MakeShared<FJsonValueObject>(Data));
}
