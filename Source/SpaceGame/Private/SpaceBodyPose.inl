// The last word on a body (SpaceBodyRig.h): read once every other solve has had its say, given back as the finished pose.

struct FBodyLast
{
	SpaceBody::FPose Before, After;
	FString NewWas; // (for the tape)
	uint32 Who = 0, Self = 0; // (Self: the same whenever they are met again; 0 for the player, who stands as the clips have it)
	FVector Over = FVector::ZeroVector; // what somebody who stands has still to go to a place beside them, in the world (FSpaceBodySteps::Over)
	FString Garment;

	static SpaceBody::FX Of(const FTransform& X) { const FQuat Q = X.GetRotation(); const FVector P = X.GetTranslation(); return {{Q.X, Q.Y, Q.Z, Q.W}, {P.X, P.Y, P.Z}}; }

	/** False when this skeleton is not one of the detailed ones. */
	static bool Read(const FCompactPose& Pose, SpaceBody::FPose& Out)
	{
		for (int32 I = 0; I < SpaceBody::Count; ++I)
		{
			const FCompactPoseBoneIndex Bone = Joint(Pose, I);
			if (Bone.IsValid()) { Out.B[I] = Of(GetBoneCompTransform(Pose, Bone)); }
			else if (I <= SpaceBody::Head || (I-SpaceBody::SideL)%SpaceBody::PerSide <= SpaceBody::Hand) { return false; }
			else { Out.B[I] = Out.B[SpaceBody::Above(I)]; }
		}
		return true;
	}

	static FCompactPoseBoneIndex Joint(const FCompactPose& Pose, const int32 I)
	{
		static const TArray<FName> Names = [] { TArray<FName> All; for (int32 B = 0; B < SpaceBody::Count; ++B) { All.Add(FName(SpaceBody::BoneName(B))); } return All; }();
		return FindCompactBone(Pose, Names[I]);
	}

	/** What the proxy knows about this frame besides the parameters it hands to every solve. */
	struct FNow
	{
		float Dt = 0.f, Aim = 0.f, Support = 0.f, Kneel = 0.f, Seated = 0.f, Ahead = 0.f, Fidget = 0.f; // Fidget: how much a captured one has the body
		float LooksUp = 0.f; // degrees: how high the thing is that they look at, with something there
		float Righted = 1.f; // (combat) getting up from the ground: how much of all this shows yet
		float Floor[2] = {0.f, 0.f}; // down on a knee: how much each hand is at the work on the ground
		bool bDead = false, bAir = false, bOther = false, bGivesUp = false;
		bool bOwnNeck = false; // the head goes by what the hands do, over a captured stand
		bool bCarriesOn = false, bCut = false; // motions are joined here; another one began in this frame
		const UAnimSequence* Clip = nullptr;
		const UAnimSequence* Upper = nullptr;
		FName Garment;
	};

	SpaceBody::FInput InputOf(const FSmartObjectPoseParams& Params, const FDailyIn& Daily, const FNow& Now) const
	{
		SpaceBody::FInput In;
		In.Dt = Now.Dt; In.Speed = Params.GroundSpeedCm;
		if (Daily.bOn) { SpaceBody::HandsOfAct(In, Daily.Shown, Daily.Weight); In.Act = Daily.Weight; }
		In.bWalking = Daily.bWalking || Params.GroundSpeedCm > 18.f;
		In.Armed = Params.bWeaponInHandR ? 1.f : 0.f; In.Aim = Now.Aim; In.Cover = Params.Cover.Weight; In.Reload = static_cast<float>(Params.ReloadAt);
		In.Seated = Now.Seated; In.Kneel = Now.Kneel; In.Effort = Params.GroundSpeedCm > 300.f ? 1.f : 0.f;
		In.bAir = Now.bAir; In.bDead = Now.bDead; In.bOther = Now.bOther; In.bOwnEyes = Params.bOwnEyes;
		if (Params.bWeaponInHandR)
		{
			In.Link = FMath::Max(In.Link, Now.Support);
			In.Hold[1] = FMath::Max(In.Hold[1], Now.Aim);
			const FQuat Q = Params.WeaponInHandR.GetRotation(); const FVector P = Params.WeaponInHandR.GetTranslation();
			const float G[7] = {float(Q.X), float(Q.Y), float(Q.Z), float(Q.W), float(P.X), float(P.Y), float(P.Z)};
			FMemory::Memcpy(In.Gun, G, sizeof(G)); In.Butt = float(Params.ButtCm.X);
		}
		if (In.Reload >= 0.f) { In.Hold[0] = In.Hold[1] = 1.f; }
		if (Params.SwapWeight > .001) { const float Free = 1.f-static_cast<float>(Params.SwapWeight); In.Link *= Free; In.Hold[0] *= Free; if (!Params.bSwapThrows) { In.Armed *= Free; In.Hold[1] *= Free; } } // (combat: between two weapons, or throwing)
		if (Params.ArmsOnBody > 0.f) { for (float& On : In.OnBody) { On = FMath::Max(On, Params.ArmsOnBody*(1.f-Daily.Weight)); } }
		if (Now.bGivesUp) { In.OnBody[0] = In.OnBody[1] = 1.f; } // (hands clasped behind the head)
		// Everything older that puts a palm somewhere on purpose.
		if (Params.bHasLeftHandLocal) { In.Hold[0] = FMath::Max(In.Hold[0], Params.HandIKAlpha*Params.FacesWork); }
		if (Params.bHasRightHandLocal) { In.Hold[1] = FMath::Max(In.Hold[1], Params.HandIKAlpha*Params.FacesWork); }
		// (The fore-end is such a place too, but there the support weight says whether the hand is still on it: this target stays set after it lets go.)
		if (Params.bHasLeftHandIKTarget && !Params.bWeaponInHandR) { In.Hold[0] = FMath::Max(In.Hold[0], Params.LeftHandIKAlpha); }
		if (Params.Panel.Touch.Weight > .001) { const int32 Side = Params.Panel.Touch.Right ? 1 : 0; In.Hold[Side] = FMath::Max(In.Hold[Side], static_cast<float>(Params.Panel.Touch.Weight)); }
		if (const float Busy = static_cast<float>(Params.Fight.HandWeight); Busy > .001f)
		{
			// (combat) The left hand has let go of the weapon for a wound, a sign, a throw or a collar.
			In.Hold[0] = FMath::Max(In.Hold[0], Busy); In.Link *= 1.f-Busy;
			if (Params.Fight.Hand == SpaceFightBody::EHand::Wound)
			{
				// (A palm on their own body may give a hand's breadth for the arm to stay outside of it.)
				In.OnBody[0] = FMath::Max(In.OnBody[0], Busy);
				static const bool bPriorWound = FParse::Param(FCommandLine::Get(), TEXT("PriorWoundHand"));
				if (!bPriorWound && Params.ReloadAt < 0.) { In.Hold[0] = FMath::Min(In.Hold[0], FMath::Lerp(In.Hold[0], .35f, Busy)); }
			}
		}
		if (Daily.Carry.On())
		{
			// (life) A load in both hands is laid on them after the pose: they stay where they are, only the elbows may turn.
			for (int32 Side = 0; Side < 2; ++Side) { In.Hold[Side] = FMath::Max(In.Hold[Side], Daily.Carry.bHas ? 1.f : static_cast<float>(FMath::Clamp(FMath::Max(Daily.Carry.Take[0], Daily.Carry.Take[1])*2., 0., 1.))); }
			In.Link = 0.f; In.Act = FMath::Max(In.Act, static_cast<float>(Daily.Carry.Weight));
		}
		for (int32 Side = 0; Side < 2; ++Side) { In.Hold[Side] = FMath::Max(In.Hold[Side], Now.Floor[Side]); }
		if (Params.CarryKind != EServiceCarry::None) { In.Hold[1] = FMath::Max(In.Hold[1], .6f); }
		if (Params.bCarryFromChest) { In.Hold[0] = In.Hold[1] = In.Link = 1.f; }
		if (Params.ScannerGrip > .001f || Params.FieldKit.Active || Params.Checkout.Active || Params.Table.Active) { In.Hold[0] = In.Hold[1] = 1.f; }
		else if (Params.Work.On()) { for (float& Each : In.Hold) { Each = FMath::Max(Each, Params.FacesWork); } }
		return In;
	}

	/** How the simpler body stood that they had until now. */
	struct FHad { bool bOn = false, bJoin = false; SpaceBody::FQ Turn[SpaceBody::Count]; bool Has[SpaceBody::Count] = {}; } Had;
	bool bTook = false; // (went on from it)
	SpaceBody::FOwnGun OwnGun;
	SpaceBody::FOwnNeck OwnNeck;
	SpaceBody::FChin Chin;
	bool bLoose = false; // (for the tape: falling by its weight now, whatever the clip goes on doing. Nobody sees that, and it was counted as leaps)

	SpaceBody::FHold Hold;
	SpaceBody::FPalm Palm;
	SpaceBody::FLies Lies; SpaceBody::FPose LaidCame; bool bLaidCame = false; // (for the tape: how they came to it)
	SpaceBody::FShape Shape;
	FName ShapeName = TEXT("?");
	const UAnimSequence* CalmOf = nullptr; bool bCalms = false; // (a captured stand, whose head is held back: SpaceBodyNeck.h)

	SpaceBody::FWeight Weight;
	SpaceBody::FFeet Feet;
	double OffStairs = 9.; // for so long no flight has been under them
	SpaceBody::FCarryOn Carry;
	SpaceBody::FRest Rest; SpaceBody::FLegs Legs; SpaceBody::FDescend Stairs; SpaceBody::FLevel Level; SpaceBody::FKept Kept; SpaceBody::FHinge Hinge; SpaceBody::FPace Pace; SpaceBody::FKneeHand Knee; SpaceBody::FNeck Neck; SpaceBody::FRound Round; SpaceBody::FBearing Bearing; SpaceBody::FSwivel Swivel; SpaceBody::FHeft Heft; SpaceBody::FReach Reach; SpaceBody::FManner Manner; SpaceBody::FFootprints Stance; SpaceBody::FSeat Seat; bool bLooked = false;
	FVector Home = FVector::ZeroVector;
	SpaceBody::FWrist Wrist;
	SpaceBody::FRise Rise;
	SpaceBody::FUpright Upright;
	double WristTurned = 0.; float WristLimit = 0.f; // (how far the reload's limit on the left wrist has come in)

	/** (combat) Whoever fights is never shown to leap, whatever went wrong before (SpaceFightNet.h). Each time it steps in it says so, with what was going on. */
	SpaceBody::FNet Net; const UAnimSequence* NetClip = nullptr; bool bNetLaid = false; float OffGround = 10.f; // (s since they lay there)
	bool Caught(SpaceBody::FPose& P, const FTransform& World, const float Dt, const UAnimSequence* Clip, const bool bLaid)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorNet"));
		if (bPrior) { return false; }
		const FQuat Q = World.GetRotation(); const FVector T = World.GetTranslation();
		const bool bHeld = Net.Solve(P, {SpaceBody::FQ{Q.X, Q.Y, Q.Z, Q.W}, {T.X, T.Y, T.Z}}, Dt, bLaid);
		if (Net.Began() || Net.GaveUp())
		{
			UE_LOG(LogTemp, Display, TEXT("[net] frame %llu person %u: %s%s %.0f deg, hips %.0f cm in %.3f s, from %s to %s"), static_cast<uint64>(GFrameCounter), Who, Net.GaveUp() ? TEXT("LETS IT THROUGH, a fourth leap in .3 s: ") : TEXT(""), Net.Told.Bone < 0 ? TEXT("-") : ANSI_TO_TCHAR(SpaceBody::BoneName(Net.Told.Bone)),
				Net.Told.Deg, Net.Told.Cm, Dt, bNetLaid ? *(TEXT("the ground, ")+GetNameSafe(NetClip)) : *GetNameSafe(NetClip), bLaid ? *(TEXT("the ground, ")+GetNameSafe(Clip)) : *GetNameSafe(Clip));
		}
		NetClip = Clip; bNetLaid = bLaid; if (bLaid) { OffGround = 0.f; }
		return bHeld;
	}
	/** Down into a squat and up again as fast as people do it, whatever asks for it (SpaceBodySink.h). -CalmSquat: asked for, until a film has shown it better. */
	SpaceBody::FSink Sink; SpaceBody::FV SinkAt; SpaceBody::FPace SinkPace; bool bSinkPaces = false;
	void Sinks(SpaceBody::FPose& P, const SpaceBody::FInput& In, const FSmartObjectPoseParams& Params, const FNow& Now)
	{
		static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("CalmSquat"));
		if (!bOn || !Params.bNotPlayer) { return; }
		SpaceBody::FSink::FSay Say; Say.Dt = In.Dt; Say.Speed = In.Speed; Say.Armed = In.Armed;
		const SpaceBody::FV Stands{In.World[0], In.World[1], In.World[2]}; Say.Base = (Stands-SinkAt).Dot(SpaceBody::FQ{In.WorldTurn[0], In.WorldTurn[1], In.WorldTurn[2], In.WorldTurn[3]}.Turn({0., 0., 1.})); SinkAt = Stands;
		for (int32 S = 0; S < 2; ++S) { Say.Hold[S] = In.Armed > .5f ? 0. : In.Hold[S]; } // (on a weapon the hands rise with the body)
		// (Down from a slide, over a wall, up from the ground: those have their own pace. Treads lift the hips as they come.)
		Say.bOff = In.bAir || In.bDead || In.bOther || In.bOwnEyes || In.Seated > .02f || Now.Righted < 1.f || (Params.Ground && Params.Ground->Surface.Valid && Params.Ground->Surface.Stairs());
		Say.Rush = Now.Upper && Now.Upper->GetName().Contains(TEXT("HitReact")) ? 1. : 0.; Say.Dive = SpaceBody::Ease(200., 300., In.Speed); Say.Duck = Params.Cover.Duck*FMath::Clamp(double(Params.Cover.Weight), 0., 1.); // (a round just went by)
		const int32 Was = Sink.Times; const double From = P.B[SpaceBody::Pelvis].T.Z; const bool bSank = Sink.Solve(P, Say);
		// (What came in goes as fast as a joint may already; what the way down or up adds to it is held to the same.)
		if (const int32 Held = SinkPace.Held; (bSank || bSinkPaces) && !Say.bOff) { SinkPace.Solve(P, In); bSinkPaces = SinkPace.Held != Held; } else { SinkPace.From(P); bSinkPaces = false; }
		if (Sink.Times != Was && SpaceBodyTape::On()) { UE_LOG(LogTemp, Display, TEXT("[squat] frame %llu person %u: the hips asked for %.0f cm, shown at %.0f, %s"), static_cast<uint64>(GFrameCounter), Who, From, P.B[SpaceBody::Pelvis].T.Z, *GetNameSafe(Now.Clip)); }
	}
	/** The last guard, for everybody and wherever their pose comes from: on their feet, on the ground, and from the one to the other (SpaceBodyGuard.h). -PriorLimbGuard leaves it out. */
	SpaceBody::FGuard Guard; float LaidFor = 0.f;
	static bool Guards() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLimbGuard")); return !bPrior; }
	bool Guarded(SpaceBody::FPose& P, const FTransform& World, const SpaceBody::FInput& In, const FVector& WorldUp, const bool bLaid, const bool bQuick, const UAnimSequence* Clip, const bool bPlayed = false)
	{
		if (!Guards()) { return false; }
		if (In.bOwnEyes) { Guard.Drop(); return false; } // (through their own eyes the weapon is where it is pointed)
		const FQuat Q = World.GetRotation(); const FVector T = World.GetTranslation(), Up = World.InverseTransformVectorNoScale(WorldUp).GetSafeNormal();
		LaidFor = bLaid ? LaidFor+In.Dt : 0.f;
		SpaceBody::FGuard::FSay Say; Say.Dt = In.Dt; Say.Speed = In.Speed; Say.bLegsOnly = bPlayed; Say.Link = bLaid ? 0. : In.Link; Say.Up = {Up.X, Up.Y, Up.Z}; Say.Floor = -(T | WorldUp.GetSafeNormal());
		// (Knocked down, dying, a shot going through the arms: fast on purpose.)
		Say.Rush = bQuick || In.bDead ? 1. : bLaid ? 1.-FMath::SmoothStep(.5, .9, static_cast<double>(LaidFor)) : 0.;
		const int32 Was = Guard.Times; const bool bHeld = Guard.Solve(P, {SpaceBody::FQ{Q.X, Q.Y, Q.Z, Q.W}, {T.X, T.Y, T.Z}}, Say);
		if (Guard.Times != Was && SpaceBodyTape::On())
		{
			UE_LOG(LogTemp, Display, TEXT("[guard] frame %llu person %u: %s%s %.2f times too fast, %s%s, held for %.2f s at the longest so far"), static_cast<uint64>(GFrameCounter), Who, Guard.Began < 0 || SpaceBody::bOneOnly(Guard.Began/2) ? TEXT("") : Guard.Began%2 ? TEXT("right ") : TEXT("left "),
				Guard.Began < 0 ? TEXT("the hips") : ANSI_TO_TCHAR(SpaceBody::JointName(Guard.Began/2)), Guard.Over, bLaid ? TEXT("on the ground, ") : TEXT(""), *GetNameSafe(Clip), Guard.Longest);
		}
		return bHeld;
	}
	/** The same for somebody on the ground, whose pose is finished without the rest of this. */
	bool CaughtLaid(FCompactPose& Pose, const FTransform& World, const float Dt, const UAnimSequence* Clip, const FVector& FloorUp = FVector::ZeroVector)
	{
		SpaceBody::FPose Is;
		if (bLoose || !Read(Pose, Is)) { Net.Drop(); Guard.Drop(); return false; } // (their weight has them, and nobody sees this pose)
		SpaceBody::FPose P = Is;
		SpaceBody::FInput In; In.Dt = Dt;
		SpaceBody::FSink::FSay Off; Off.Dt = Dt; Off.bOff = true; const bool bSunk = Sink.Solve(P, Off);
		const bool bNet = Caught(P, World, Dt, Clip, true), bGuard = Guarded(P, World, In, FloorUp.IsNearlyZero() ? World.GetUnitAxis(EAxis::Z) : FloorUp, true, false, Clip);
		if (!bNet && !bGuard && !bSunk) { return false; }
		const SpaceBody::FV Hips = P.B[0].T-Is.B[0].T;
		const FCompactPoseBoneIndex Bone = Joint(Pose, 0), Above = Pose.GetParentBoneIndex(Bone);
		const FVector Move(Hips.X, Hips.Y, Hips.Z);
		Pose[Bone].AddToTranslation(Above.IsValid() ? GetBoneCompTransform(Pose, Above).InverseTransformVector(Move) : Move);
		for (int32 I = SpaceBody::Pelvis; I < SpaceBody::Count; ++I)
		{
			if (const int32 B = I >= SpaceBody::SideL ? (I-SpaceBody::SideL)%SpaceBody::PerSide : 0; B > SpaceBody::Hand && B < SpaceBody::Thigh) { continue; } // (fingers go with the hand)
			if (const SpaceBody::FQ& Q = P.B[I].R; Joint(Pose, I).IsValid()) { SetBoneCompRotation(Pose, Joint(Pose, I), FQuat(Q.X, Q.Y, Q.Z, Q.W)); }
		}
		Pose.NormalizeRotations();
		return true;
	}

	SpaceBody::FSlack Slack; double SlackRaw[2][2] = {{9., 9.}, {9., 9.}};
	/** How far off the body the arms were before the jacket was fitted under them (SpaceBodySlack.h). Told once a frame, used up by the solve. */
	void ArmsWere(const FCompactPose& Pose)
	{
		const auto At = [&](const int32 I, SpaceBody::FV& Out) { const FCompactPoseBoneIndex Bone = Joint(Pose, I); if (!Bone.IsValid()) { return false; } const FVector T = GetBoneCompTransform(Pose, Bone).GetTranslation(); Out = {T.X, T.Y, T.Z}; return true; };
		SpaceBody::FV Low, High, A[2], E[2], W[2];
		if (!At(SpaceBody::Spine2, Low) || !At(SpaceBody::Neck1, High)) { return; }
		for (int32 S = 0; S < 2; ++S) { if (!At(SpaceBody::Of(SpaceBody::Upper, S), A[S]) || !At(SpaceBody::Of(SpaceBody::Lower, S), E[S]) || !At(SpaceBody::Of(SpaceBody::Hand, S), W[S])) { return; } }
		const SpaceBody::FV Tall = (High-Low).Unit(), Left = (A[0]-A[1]).Across(Tall).Unit({1., 0., 0.});
		for (int32 S = 0; S < 2; ++S) { const SpaceBody::FV Out = S ? Left*-1. : Left; SlackRaw[S][0] = (E[S]-A[S]).Unit().Dot(Out); SlackRaw[S][1] = (W[S]-E[S]).Unit().Dot(Out); }
	}

	/** Run last: feet that would jump step instead (SpaceBodyFeet.h), weight (SpaceBodyEase.h), then arms that ended up inside the body come out of it (SpaceBodyHold.h). */
	/** (combat) Nothing of what it carried over holds any more: they have been on the ground meanwhile, where this does not run. */
	void Anew() { Sink.bFresh = Weight.bFresh = Feet.bFresh = Rest.bFresh = Legs.bFresh = Stairs.bFresh = Level.bFresh = Hold.bFresh = Palm.bFresh = Hinge.bFresh = Pace.bFresh = Wrist.bFresh = Knee.bFresh = Neck.bFresh = Round.bFresh = Bearing.bFresh = Swivel.bFresh = Heft.bFresh = Reach.bFresh = Manner.bFresh = Stance.bFresh = Seat.bFresh = Carry.bFresh = Slack.bFresh = Upright.bFresh = true; Kept = {}; }

	/** An arm laid through a thigh or into the ribs of somebody on the ground is laid beside them instead (SpaceBodyLies.h). */
	bool Lay(FCompactPose& Pose, const FSmartObjectPoseParams& Params, const FSpaceRidePose& Laid, const FNow& Now)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorArmsLie"));
		if (bPrior || bLoose || Laid.FloorUp.IsNearlyZero() || !Read(Pose, Before)) { return false; }
		if (ShapeName != Now.Garment) { ShapeName = Now.Garment; Shape = SpaceBody::ShapeOf(TCHAR_TO_ANSI(*Now.Garment.ToString())); }
		const FVector Up = Params.BodyToWorld.InverseTransformVectorNoScale(Laid.FloorUp).GetSafeNormal(), Floor = Params.BodyToWorld.InverseTransformPosition(Laid.FloorCm);
		After = LaidCame = Before; bLaidCame = true;
		static const bool bSooner = FParse::Param(FCommandLine::Get(), TEXT("LieSooner")); Lies.Asks = bSooner ? 15. : 70.; // (until a film has shown it better)
		Lies.Solve(After, Shape, {Up.X, Up.Y, Up.Z}, Up | Floor, Now.Dt);
		bool bChanged = false;
		for (int32 Side = 0; Side < 2; ++Side) for (const int32 Part : {SpaceBody::Upper, SpaceBody::Lower, SpaceBody::Hand})
		{
			const int32 I = SpaceBody::Of(Part, Side); const SpaceBody::FQ& Q = After.B[I].R; const SpaceBody::FQ& Was = Before.B[I].R;
			if (FMath::Abs(Q.X*Was.X+Q.Y*Was.Y+Q.Z*Was.Z+Q.W*Was.W) > 1.-1.e-10 && !bChanged) { continue; }
			SetBoneCompRotation(Pose, Joint(Pose, I), FQuat(Q.X, Q.Y, Q.Z, Q.W)); bChanged = true;
		}
		if (bChanged) { Pose.NormalizeRotations(); }
		return bChanged;
	}

	/** People thrown or shot down lie as they are laid, without any of this; the check is to see them all the same. */
	void TapeLaid(const FCompactPose& Pose, const FSmartObjectPoseParams& Params, const FDailyIn& Daily, const FNow& Now)
	{
		if (!SpaceBodyTape::On() || bLoose || Now.Dt <= 0.f || !Read(Pose, After)) { return; }
		SpaceBody::FInput In = InputOf(Params, Daily, Now);
		const FVector At = Params.BodyToWorld.GetTranslation()-SpaceBodyTape::Origin(Params.BodyToWorld.GetTranslation()); const FQuat Q = Params.BodyToWorld.GetRotation();
		for (int32 I = 0; I < 3; ++I) { In.World[I] = float(At[I]); }
		In.WorldTurn[0] = float(Q.X); In.WorldTurn[1] = float(Q.Y); In.WorldTurn[2] = float(Q.Z); In.WorldTurn[3] = float(Q.W);
		SpaceBodyTape::Put(Who, Now.Garment.ToString(), FString::Printf(TEXT("laid down|%d||||"), static_cast<int32>(Params.Overlay)), In, bLaidCame ? LaidCame : After, After); bLaidCame = false;
	}

	void Apply(FCompactPose& Pose, const FSmartObjectPoseParams& Params, const FDailyIn& Daily, const FNow& Now)
	{
		static const bool bPriorHold = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyHold")), bPriorWeight = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyWeight")), bPriorFeet = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyFeet")), bPriorRest = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyRest")), bPriorLegs = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyLegs"));
		const bool bTape = SpaceBodyTape::On();
		Lies.bFresh = true; // (on their feet)
		// (For the tape alone: looks that do not get onto it, and whatever began anew, as limbs leapt there and nothing on the tape said why.)
		const auto Lost = [&](const TCHAR* Why) { if (bTape) { UE_LOG(LogTemp, Display, TEXT("[lost] frame %llu person %u told %.3f: %s"), static_cast<uint64>(GFrameCounter), Who, Now.Dt, Why); } };
		if (bTape && !bLooked) { Lost(TEXT("first look of a new body")); }
		if (bTape && bLooked)
		{
			FString New; const auto Is = [&](const bool bNew, const TCHAR* Name) { if (bNew) { New += Name; New += TEXT(' '); } };
			Is(Pace.bFresh, TEXT("pace")); Is(Hold.bFresh, TEXT("hold")); Is(Weight.bFresh, TEXT("weight")); Is(Rest.bFresh, TEXT("rest")); Is(Feet.bFresh, TEXT("feet")); Is(Legs.bFresh, TEXT("legs")); Is(Level.bFresh, TEXT("level"));
			Is(Round.bFresh, TEXT("round")); Is(Swivel.bFresh, TEXT("swivel")); Is(Heft.bFresh, TEXT("heft")); Is(Reach.bFresh, TEXT("reach")); Is(Now.bCarriesOn && Carry.bFresh, TEXT("carry")); Is(ShapeName != Now.Garment, TEXT("garment"));
			if (New != NewWas && !New.IsEmpty()) { Lost(*(TEXT("anew: ")+New)); }
			NewWas = New;
		}
		if (bTape && bLooked && Now.Dt <= 0.f) { Lost(TEXT("no time went by")); }
		if (bTape && !Read(Pose, Before)) { Lost(TEXT("a joint is missing")); }
		if ((bPriorHold && bPriorWeight && bPriorFeet && bPriorRest && bPriorLegs && !bTape && !Now.bCarriesOn) || !Read(Pose, Before)) { return; }
		// (The first look at somebody comes before any time has gone by and may not be a pose of theirs yet: nothing is carried on from it.)
		static const bool bPriorFirst = FParse::Param(FCommandLine::Get(), TEXT("PriorFirstLook"));
		if (!bPriorFirst && !bLooked && Now.Dt <= 0.f)
		{
			// (But somebody who had a simpler body until now is seen in this frame, and goes on standing as they stood.)
			if (Had.bOn && Had.bJoin && Now.bCarriesOn) { const SpaceBody::FPose Old = SpaceBody::FCarryOn::As(Before, Had.Turn, Had.Has, Now.Seated < .02f && !Now.bAir); if (const FCompactPoseBoneIndex Hips = Joint(Pose, SpaceBody::Pelvis); Hips.IsValid()) { FTransform X = GetBoneCompTransform(Pose, Hips); X.AddToTranslation(FVector(0., 0., Old.B[SpaceBody::Pelvis].T.Z-Before.B[SpaceBody::Pelvis].T.Z)); const FCompactPoseBoneIndex Up = Pose.GetParentBoneIndex(Hips); Pose[Hips] = Up.IsValid() ? X.GetRelativeTransform(GetBoneCompTransform(Pose, Up)) : X; } for (int32 I = 0; I < SpaceBody::Count; ++I) { if (Joint(Pose, I).IsValid()) { const SpaceBody::FQ& Q = Old.B[I].R; SetBoneCompRotation(Pose, Joint(Pose, I), FQuat(Q.X, Q.Y, Q.Z, Q.W)); } } Pose.NormalizeRotations(); }
			return;
		}
		bLooked = true;
		After = Before;
		SpaceBody::FInput In = InputOf(Params, Daily, Now);
		const FVector Stands = Params.BodyToWorld.GetTranslation();
		if (!bTape && FVector::DistSquared(Stands, Home) > FMath::Square(50000.)) { Home = Stands; Weight.bFresh = Feet.bFresh = Rest.bFresh = Legs.bFresh = Carry.bFresh = Level.bFresh = Hinge.bFresh = Round.bFresh = true; }
		const FVector At = Stands-(bTape ? SpaceBodyTape::Origin(Stands) : Home);
		const FQuat Faces = Params.BodyToWorld.GetRotation();
		In.World[0] = float(At.X); In.World[1] = float(At.Y); In.World[2] = float(At.Z);
		In.WorldTurn[0] = float(Faces.X); In.WorldTurn[1] = float(Faces.Y); In.WorldTurn[2] = float(Faces.Z); In.WorldTurn[3] = float(Faces.W);
		// (A knee that a captured walk bent backwards at the heel comes round before anything moves the foot: SpaceBodyAhead.h.)
		static const bool bPriorKneeAhead = FParse::Param(FCommandLine::Get(), TEXT("PriorKneeAhead"));
		if (!bPriorKneeAhead && SpaceBody::FAhead::For(In)) { SpaceBody::FAhead::Solve(After); }
		static const bool bPriorRise = FParse::Param(FCommandLine::Get(), TEXT("PriorStopRise"));
		if (!bPriorRise) { Rise.Solve(After, In, Now.Clip && Now.Clip->GetName().Contains(TEXT("Sprint_Stop"))); }
		static const bool bPriorPlant = FParse::Param(FCommandLine::Get(), TEXT("PriorFootPlant"));
		if (bPriorPlant) { Carry.bPlants = false; Carry.Whole.Still = 9.; }
		static const bool bPriorSetOff = FParse::Param(FCommandLine::Get(), TEXT("PriorSetOff")); static const bool bSetOff = FParse::Param(FCommandLine::Get(), TEXT("SetOff")); Carry.Plant.bSetsOff = bSetOff && !bPriorSetOff; // (asked for, until the leaps of the fights are understood)
		static const bool bPriorHighStep = FParse::Param(FCommandLine::Get(), TEXT("PriorHighStep"));
		Carry.Plant.bLowStep = Feet.bLowStep = !bPriorHighStep; Carry.Plant.Ahead = {Over.X, Over.Y, Over.Z};
		// (While somebody captured turns on the spot, ours put in a step of its own between their two and the hips sank to it: SpaceBodyPlant.h. Until a film has shown it better.)
		static const bool bTakeFeet = FParse::Param(FCommandLine::Get(), TEXT("TakeFeet")); Carry.Plant.bTake = Feet.bTake = bTakeFeet && Now.Clip && Now.Clip->GetName().Contains(TEXT("Stand_Turn"));
		static const bool bPriorAgain = FParse::Param(FCommandLine::Get(), TEXT("PriorJoinAgain")), bPriorCoverFeet = FParse::Param(FCommandLine::Get(), TEXT("PriorCoverFeet")), bPriorKneeFloor = FParse::Param(FCommandLine::Get(), TEXT("PriorKneeFloor"));
		Carry.bKneesThrough = bPriorKneeFloor; Carry.Whole.bEndless = bPriorAgain; Carry.Plant.bLeads = !bPriorCoverFeet;
		static const bool bPriorShift = FParse::Param(FCommandLine::Get(), TEXT("PriorShift")); Carry.Plant.bShifts = !bPriorShift && Params.bNotPlayer;
		// (Every second shot looked like another pose that the arms had to be led over to, and nothing was left of its kick.)
		static const bool bPriorKickJoin = FParse::Param(FCommandLine::Get(), TEXT("PriorKickJoin")); Carry.bKicks = !bPriorKickJoin && Params.RecoilPitchDeg > .2f;
		static const bool bPriorSwapPace = FParse::Param(FCommandLine::Get(), TEXT("PriorSwapPace"));
		if (Now.bCarriesOn) { Carry.bTold = Now.bCut; if (Had.bOn && Had.bJoin) { const SpaceBody::FPose Old = SpaceBody::FCarryOn::As(After, Had.Turn, Had.Has, Now.Seated < .02f && !Now.bAir); Carry.Takes(Old, In); bTook = true; if (!bPriorSwapPace) { Pace.From(Old); const FQuat Q = Params.BodyToWorld.GetRotation(); const FVector T = Params.BodyToWorld.GetTranslation(); Guard.From(Old, {SpaceBody::FQ{Q.X, Q.Y, Q.Z, Q.W}, {T.X, T.Y, T.Z}}); } } Carry.Solve(After, In); Feet.bTold = bPriorPlant && Carry.bBegan; }
		else { Carry.bFresh = true; Feet.bTold = false; }
		// (The simple body's last pose goes onto the tape as well, or nobody could count what leaps as the one gives way to the other.)
		if (bTape && Had.bOn && Now.Dt > 0.f) { const SpaceBody::FPose Old = SpaceBody::FCarryOn::As(Before, Had.Turn, Had.Has, Now.Seated < .02f && !Now.bAir); SpaceBodyTape::Put(Who, Now.Garment.ToString(), TEXT("as before|"), In, Old, Old, 1); }
		Had.bOn = false;
		// (Everybody carries themselves in their own way: SpaceBodyBearing.h.)
		static const bool bPriorBearing = FParse::Param(FCommandLine::Get(), TEXT("PriorBearing"));
		static const bool bPriorStoopRoom = FParse::Param(FCommandLine::Get(), TEXT("PriorStoopRoom")); Bearing.bRoom = !bPriorStoopRoom;
		if (!bPriorBearing && Self) { Bearing.For(Self); Bearing.Solve(After, In); }
		// (And what hangs from a hand weighs something: SpaceBodyHeft.h.)
		static const bool bPriorHeft = FParse::Param(FCommandLine::Get(), TEXT("PriorHeft"));
		if (!bPriorHeft) { Heft.Solve(After, In); }
		// (At full speed nobody lies as far forward as while they push off: SpaceBodyUpright.h.)
		static const bool bPriorRunUpright = FParse::Param(FCommandLine::Get(), TEXT("PriorRunUpright"));
		static const bool bPriorRunTall = FParse::Param(FCommandLine::Get(), TEXT("PriorRunTall")); Upright.bTall = !bPriorRunTall;
		if (!bPriorRunUpright) { Upright.Solve(After, In, Now.Clip && (Now.Clip->GetName().Contains(TEXT("Sprint_Stop")) || Now.Clip->GetName().Contains(TEXT("Run_Stop")))); }
		// (Hands held out to something far off bring the body with them: SpaceBodyReach.h.)
		static const bool bPriorReach = FParse::Param(FCommandLine::Get(), TEXT("PriorReach"));
		if (!bPriorReach) { Reach.Solve(After, In); }
		SpaceBody::FPose Joined = After; // (hands that hold something: from here)
		// (A hand on its way to a job holds nothing yet, and on the way down to one knee it goes by the knee: SpaceBodyKnee.h.)
		static const bool bPriorKnee = FParse::Param(FCommandLine::Get(), TEXT("PriorKneeHand"));
		const SpaceBody::FInput Told = In;
		if (!bPriorKnee && Now.bCarriesOn) { SpaceBody::OnTheWay(In, Joined, Before); }
		// (Over a step the hips take the time a knee takes: SpaceBodyLevel.h.)
		static const bool bPriorLevel = FParse::Param(FCommandLine::Get(), TEXT("PriorStepHips"));
		if (!bPriorLevel) { Level.Solve(After, In); }
		static const bool bPriorRound = FParse::Param(FCommandLine::Get(), TEXT("PriorHipsRound"));
		if (!bPriorRound) { Round.Solve(After, In); }
		if (!bPriorFeet) { Feet.Solve(After, In); }
		// (And walks and swings their arms in a way of their own: SpaceBodyManner.h.)
		static const bool bPriorManner = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyManner"));
		if (!bPriorManner) { Manner.For(Self ? Self : Who); Manner.Solve(After, In); }
		// (And stands on feet of their own: SpaceBodyStance.h.)
		static const bool bPriorStance = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyStance"));
		// (On a flight each foot has its tread: set a little further ahead there, the toes went into the next riser. The treads are lost now and then for a frame.)
		static const bool bPriorOneTread = FParse::Param(FCommandLine::Get(), TEXT("PriorOneTread"));
		OffStairs = !bPriorOneTread && Params.Ground && Params.Ground->Surface.Valid && Params.Ground->Surface.Stairs() ? 0. : FMath::Min(OffStairs+In.Dt, 9.);
		// (Whoever waits stands on one leg, the hips and the trunk off the line of the feet, over a captured wait too. A captured fidget still has its own feet.)
		static const bool bPriorAtEase = FParse::Param(FCommandLine::Get(), TEXT("PriorAtEase"));
		const bool bEase = !bPriorAtEase && Params.bNotPlayer && In.Armed < .5f && (Now.Fidget <= .02f || Now.Fidget <= Params.Waits+.001f);
		if (!bPriorStance && !bPriorRest) { Stance.Own = Own(Self ? Self : Who); Stance.Load = Rest.Load; Stance.bHeld = (Now.Fidget > .02f && !bEase) || OffStairs < .3; Stance.bAtEase = bEase && Daily.Shown.Act != SpaceDaily::EAct::RestBag && Daily.Shown.Act != SpaceDaily::EAct::RestToolbox; Stance.Solve(After, In); }
		// (Nor sits like the next one: SpaceBodySeat.h.)
		static const bool bPriorSeatLegs = FParse::Param(FCommandLine::Get(), TEXT("PriorSeatLegs"));
		if (!bPriorSeatLegs) { Seat.Own = Own(Self ? Self : Who); Seat.Solve(After, In); }
		static const bool bPriorTallStand = FParse::Param(FCommandLine::Get(), TEXT("PriorTallStand"));
		if (!bPriorRest) { Rest.Own = Own(Self ? Self : Who); Rest.bPriorTall = bPriorTallStand; Rest.Yields = bEase ? 0.f : Now.Fidget; Rest.bAtEase = bEase; Rest.bLed = Params.Waits > .5f; Rest.Solve(After, In); }
		if (!bPriorWeight) { Weight.Own = Own(Self ? Self : Who); Weight.Ahead = Now.Ahead; Weight.Solve(After, In); }
		if (static const bool bPriorStairs = FParse::Param(FCommandLine::Get(), TEXT("PriorStairReach")); !bPriorStairs)
		{
			const SpaceGround::FProfile* Under = Params.Ground && Params.Ground->Surface.Valid ? &Params.Ground->Surface : nullptr;
			// (Somebody captured on a flight reaches for the tread by themselves.)
			Stairs.Solve(After, In, Under && Under->Stairs() && FMath::Abs(Params.Ground->Source.Steps) < .5, [Under](double Y) { return Under ? Under->Height(0., Y) : 0.; });
		}
		// (A foot left standing turns on its ball before the leg is wrung: SpaceBodySwivel.h.)
		static const bool bPriorSwivel = FParse::Param(FCommandLine::Get(), TEXT("PriorSwivel"));
		if (!bPriorSwivel) { Swivel.Solve(After, In); }
		if (static const bool bPriorLegPace = FParse::Param(FCommandLine::Get(), TEXT("PriorLegPace")); bPriorLegPace) { Legs.Quick = 13.; }
		if (!bPriorLegs) { Legs.Solve(After, In); }
		{
			// (combat) A weapon at the shoulder goes with the shoulder. With the hips held back as somebody got up, the hands stayed
			// where the whole of the rise would have had them, and the rifle hung in the air above their head.
			static const bool bPriorRides = FParse::Param(FCommandLine::Get(), TEXT("PriorAimRides"));
			const SpaceBody::FV Late = (After.B[SpaceBody::Pelvis].T-Joined.B[SpaceBody::Pelvis].T)*double(FMath::Max(In.Aim, Params.bWeaponInHandR ? In.Cover : 0.f));
			if (!bPriorRides && In.Armed > .5f) { for (int32 S = 0; S < 2; ++S) { SpaceBody::FV& T = Joined.B[SpaceBody::Of(SpaceBody::Hand, S)].T; T = T+Late; } }
		}
		SpaceBody::KeepHands(After, Joined, In, Kept);
		if (!bPriorKnee) { Knee.Solve(After, Before, In); }
		if (!bPriorHold)
		{
			if (ShapeName != Now.Garment) { ShapeName = Now.Garment; Shape = SpaceBody::ShapeOf(TCHAR_TO_ANSI(*Now.Garment.ToString())); Hold.bFresh = true; }
			static const bool bPriorRound = FParse::Param(FCommandLine::Get(), TEXT("PriorComeRound"));
			Hold.bComesRound = !bPriorRound; Hold.bEases = SpaceDaily::bSoftReach;
			static const bool bPriorBears = FParse::Param(FCommandLine::Get(), TEXT("PriorBears"));
			Hold.bBears = !bPriorBears;
			static const bool bPriorElbow = FParse::Param(FCommandLine::Get(), TEXT("PriorElbowSide"));
			Hold.bNoBack = !bPriorElbow;
			// (A hand on the hip lies on it: SpaceBodyPalm.h.)
			// (Only with -PalmOnHip: filmed beside the hips without it, nobody could tell which was which from three metres.)
			static const bool bPalm = FParse::Param(FCommandLine::Get(), TEXT("PalmOnHip"));
			if (bPalm) { Palm.Solve(After, Shape, In); }
			// (Arms that hang, first: as close as they were captured, or as the clothes let them.)
			static const bool bPriorArmsHang = FParse::Param(FCommandLine::Get(), TEXT("PriorArmsHang")), bPriorWalkArms = FParse::Param(FCommandLine::Get(), TEXT("PriorWalkArms"));
			if (!bPriorArmsHang)
			{
				for (int32 S = 0; S < 2; ++S) for (int32 I = 0; I < 2; ++I) { Slack.Raw[S][I] = SlackRaw[S][I]; SlackRaw[S][I] = 9.; }
				static const bool bPriorAhead = FParse::Param(FCommandLine::Get(), TEXT("PriorHandsAhead")); // (both hands before the thighs for a whole wait, round nothing)
				Slack.Most = bPriorAhead ? .17 : .03;
				Slack.Own = Own(Self ? Self : Who); Slack.bWalks = !bPriorWalkArms; Slack.Solve(After, Shape, In);
			}
			Hold.Solve(After, Shape, In);
		}
		// (Nothing moves by this: only how arms and legs are rolled about themselves.)
		static const bool bPriorHinge = FParse::Param(FCommandLine::Get(), TEXT("PriorHinge"));
		static const bool bPriorWrung = FParse::Param(FCommandLine::Get(), TEXT("PriorWrung")); Hinge.bSameWay = !bPriorWrung;
		if (!bPriorHinge) { Hinge.Solve(After, In); }
		// (Nor a head past the shoulder, whatever all wants it turned: SpaceBodyNeck.h.)
		static const bool bPriorNeck = FParse::Param(FCommandLine::Get(), TEXT("PriorNeckTurn")), bPriorHeadClear = FParse::Param(FCommandLine::Get(), TEXT("PriorHeadClear")); Neck.bClears = !bPriorHeadClear;
		static const bool bPriorStoopHead = FParse::Param(FCommandLine::Get(), TEXT("PriorStoopHead")); {
			using EHas = ESpaceLocomotionOverlay;
			Neck.bStoops = !bPriorStoopHead && !Now.bOwnNeck && Params.Overlay != EHas::ArmedAimRifle && Params.Overlay != EHas::ArmedPatrolRifleLow && Params.Overlay != EHas::CombatCoverLow && Params.Overlay != EHas::CombatCoverHigh;
		}
		static const bool bPriorCalmHead = FParse::Param(FCommandLine::Get(), TEXT("PriorCalmHead"));
		if (Now.Clip != CalmOf) { CalmOf = Now.Clip; const FString Name = GetNameSafe(Now.Clip); bCalms = !bPriorCalmHead && (Name.StartsWith(TEXT("MH_Wait_")) || Name.StartsWith(TEXT("MH_Talk_")) || Name.StartsWith(TEXT("MH_Tell_")) || Name.StartsWith(TEXT("MH_Cup")) || Name.StartsWith(TEXT("MH_Box_"))); }
		Neck.Calms = FMath::Clamp(Neck.Calms+(bCalms && !Now.bOwnNeck ? 2.5f : -2.5f)*Now.Dt, 0.f, 1.f);
		if (!bPriorNeck && !In.bOther) { Neck.Solve(After, In); }
		// (Nor the left hand further about its forearm than a wrist goes, while a magazine is changed: SpaceBodyWrist.h. It comes and goes over a moment.)
		static const bool bPriorWristPace = FParse::Param(FCommandLine::Get(), TEXT("PriorWristPace")), bPriorAnyWrist = FParse::Param(FCommandLine::Get(), TEXT("PriorReloadWrist"));
		if (!bPriorWristPace && !bPriorAnyWrist)
		{
			WristLimit = FMath::Clamp(WristLimit+(Params.ReloadAt >= 0. ? 5.f : -5.f)*Now.Dt, 0.f, 1.f);
			const FQuat Straight = Pose.GetRefPose(Joint(Pose, SpaceBody::Of(SpaceBody::Hand, 0))).GetRotation();
			Wrist.Solve(After, 0, {Straight.X, Straight.Y, Straight.Z, Straight.W}, SpaceBody::Ease(WristLimit));
		}
		// (Nor do they stand about with their head in their neck, at nothing: SpaceBodyChin.h. -ChinDown, until a film has shown it better.)
		static const bool bChinDown = FParse::Param(FCommandLine::Get(), TEXT("ChinDown"));
		if (bChinDown && Params.bNotPlayer) { Chin.Up = Now.LooksUp; Chin.Solve(After, In); }
		// (And no joint faster than a joint: SpaceBodyPace.h. Through their own eyes the weapon has to be where it is pointed.)
		static const bool bPriorPace = FParse::Param(FCommandLine::Get(), TEXT("PriorPace"));
		static const bool bPriorPaceFloor = FParse::Param(FCommandLine::Get(), TEXT("PriorPaceFloor")); Pace.bFloor = !bPriorPaceFloor; static const bool bPriorHandWay = FParse::Param(FCommandLine::Get(), TEXT("PriorHandWay")); Pace.bHandWay = !bPriorHandWay;
		if (!bPriorPace && (!In.bOwnEyes || Now.bCarriesOn)) { Pace.Solve(After, In); } else { Pace.bFresh = true; }
		// (Nor do they look into their own collar: SpaceBodyOwn.h.)
		static const bool bPriorOwnNeck = FParse::Param(FCommandLine::Get(), TEXT("PriorOwnNeck"));
		if (!bPriorOwnNeck) { OwnNeck.Solve(After, In, Params.EyesAhead, {Params.AimComp.X, Params.AimComp.Y, 0.}); }
		// (And where that is pointed, it is in this very frame: SpaceBodyGun.h.)
		if (Now.bCarriesOn) { OwnGun.Solve(After, Before, In); }
		In = Told; // (the tape has it as it came)
		// (combat) Lying down nothing is put right, and on their feet everything was, from one frame to the next: up from the ground both thighs leapt forty degrees.
		if (static const bool bPriorUpSolve = FParse::Param(FCommandLine::Get(), TEXT("PriorUpSolve")); !bPriorUpSolve && Now.Righted < 1.f)
		{
			After.B[0].T = SpaceBody::Mix(Before.B[0].T, After.B[0].T, Now.Righted);
			for (int32 I = 0; I < SpaceBody::Count; ++I) { After.B[I].R = SpaceBody::Mix(Before.B[I].R, After.B[I].R, Now.Righted); }
		}
		if (Params.bNotPlayer && (Params.Fight.bOn || Params.Cover.Weight > 0.f || (OffGround += Now.Dt) < .5f || Net.Blends())) 
		{
			const SpaceBody::FPose Own = After;
			Caught(After, Params.BodyToWorld, Now.Dt, Now.Clip, false);
			if (static const bool bPriorNetHolds = FParse::Param(FCommandLine::Get(), TEXT("PriorNetHolds")); !bPriorNetHolds) { Net.Holds(After, Own, Params.bWeaponInHandR ? In.Link : 0., Now.Dt); }
		}
		else { Net.Drop(); }
		Sinks(After, In, Params, Now);
		Guarded(After, Params.BodyToWorld, In, Params.BodyToWorld.GetUnitAxis(EAxis::Z), false, Now.Clip && Now.Clip->GetName().Contains(TEXT("_Death_")), Now.Clip, !Params.bNotPlayer);
		// Parents first; the fingers go with the hands.
		bool bChanged = false;
		if (const SpaceBody::FV Hips = After.B[0].T-Before.B[0].T; Hips.Size() > 1.e-4)
		{
			const FCompactPoseBoneIndex Bone = Joint(Pose, 0), Above = Pose.GetParentBoneIndex(Bone);
			const FVector Move(Hips.X, Hips.Y, Hips.Z);
			Pose[Bone].AddToTranslation(Above.IsValid() ? GetBoneCompTransform(Pose, Above).InverseTransformVector(Move) : Move);
			bChanged = true;
		}
		const bool bFingers = Now.bCarriesOn && Carry.Whole.Blends();
		for (int32 I = SpaceBody::Pelvis; I < SpaceBody::Count; ++I)
		{
			if (const int32 B = I >= SpaceBody::SideL ? (I-SpaceBody::SideL)%SpaceBody::PerSide : 0; B > SpaceBody::Hand && B < SpaceBody::Thigh && (!bFingers || !Joint(Pose, I).IsValid())) { continue; }
			const SpaceBody::FQ& Q = After.B[I].R; const SpaceBody::FQ& Was = Before.B[I].R;
			if (!bChanged && FMath::Abs(Q.X*Was.X+Q.Y*Was.Y+Q.Z*Was.Z+Q.W*Was.W) > 1.-1.e-10) { continue; }
			SetBoneCompRotation(Pose, Joint(Pose, I), FQuat(Q.X, Q.Y, Q.Z, Q.W));
			bChanged = true;
		}
		// (That limit comes and goes over a moment: from one frame to the next the hand was wrung round by a third of a turn as the magazine change began.)
		static const bool bPriorWristEase = FParse::Param(FCommandLine::Get(), TEXT("PriorWristEase"));
		const float WristWas = WristLimit;
		if (bPriorWristPace) { WristLimit = bPriorWristEase ? (Params.ReloadAt >= 0. ? 1.f : 0.f) : FMath::Clamp(WristLimit+(Params.ReloadAt >= 0. ? 5.f : -5.f)*Now.Dt, 0.f, 1.f); }
		if (static const bool bPriorWrist = FParse::Param(FCommandLine::Get(), TEXT("PriorReloadWrist")); bPriorWristPace && !bPriorWrist && WristLimit > 0.f && bChanged)
		{
			// The elbow has come away from the belly by now, and with it the forearm has turned under the hand: no further than a wrist goes.
			static const FName Forearm(TEXT("lowerarm_l")), Free(TEXT("hand_l"));
			if (WristWas == 0.f && !bPriorWristEase) { WristTurned = 0.; EaseWristTurn(Pose, Forearm, Free, 180., &WristTurned, 9.); } // (starts from how it is)
			EaseWristTurn(Pose, Forearm, Free, 94.+86.*(1.-FMath::SmoothStep(0.f, 1.f, WristLimit)), bPriorWristEase ? nullptr : &WristTurned, 14.*Now.Dt);
		}
		if (bChanged) { Pose.NormalizeRotations(); }
		if (bChanged && bTape) { Read(Pose, After); } // (what the skeleton shows now, not what was meant)
		if (bTape && !bLoose && Now.Dt > 0.f)
		{
			const FString Act = Daily.bOn ? FString(ANSI_TO_TCHAR(SpaceDaily::ActOf(Daily.Shown.Act).Words)) : FString(TEXT("-"));
			SpaceBodyTape::Put(Who, Now.Garment.ToString(), FString::Printf(TEXT("%s|%d|%s|%s|%s|%s"), *Act, static_cast<int32>(Params.Overlay), *GetNameSafe(Now.Clip), *GetNameSafe(Now.Upper),
				*Params.HeldPropId.ToString(), Params.Cover.Weight > .01f ? (Params.Cover.bLow ? TEXT("low cover") : TEXT("tall cover")) : TEXT("")), In, Before, After);
		}
	}

	/** -1 to 1, somebody's own for good. */
	static double Own(const uint32 Who) { return ((Who*2654435761u)>>16)/32767.5-1.; }
};
