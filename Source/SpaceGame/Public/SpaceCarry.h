#pragma once

#include "SpaceDailySolve.h"

// Lifting, carrying and setting down. In SpaceDaily.h the hands lead and a thing goes along with them. A load is
// the other way about: it stands somewhere, it has weight, and the body goes to it, gets under it and gives way to it.
// So here the load has a place of its own each instant, the hands keep to their holds on it, and the trunk, the hips
// and the feet are worked out from how low it is and how much it weighs.
//
// One number runs a lift: 0 the load stands, 1 it is where it is carried. Everything (legs first, then the back, then
// the arms) is a function of it, and setting down is the same way back at another pace.
//
// Centimetres, radians, kilograms; +X the person's right, +Y ahead, +Z up. No engine types: drawn and measured offline.
namespace SpaceCarry
{
	using SpaceDaily::FVec; using SpaceDaily::FAxes; using SpaceDaily::FHand; using SpaceDaily::FShown; using SpaceDaily::FBones;
	using SpaceDaily::Ease; using SpaceDaily::Mix; using SpaceDaily::EFrame;

	enum class ELoad : std::uint8_t { None, Parcel, Carton, Tote, Crate, Case, Sack, Pallet, Trunk, Kit, Tow, Count };
	/** Where it is while they walk. */
	enum class EHold : std::uint8_t { Low, Hug, Hip, Shoulder, Drape, Push, Side, Hand, Pull };

	struct FLoad
	{
		const char* Words = "";
		double Wide = 40., Deep = 30., High = 30.; // across, away from them, up, as it is picked up
		double Mass = 8.;
		EHold Hold = EHold::Hug;
		double Pace = 110.;                        // cm/s with it
		FHand Pick[2], Keep[2];                    // the holds (left, right) while it is lifted and while it is carried, on the load's own directions
		FHand Under;                               // where the hand that is not needed any more helps on the way
	};

	inline FHand On(const FVec& At, const FVec& Finger, const FVec& Palm, double Close, const FVec& Pole = {})
	{
		FHand H; H.In = EFrame::Work; H.At = At; H.Finger = Finger; H.Palm = Palm; H.Close = Close; H.Pole = Pole;
		return H;
	}
	/** Only the one hand has it. */
	inline bool OneHand(EHold H) { return H == EHold::Side || H == EHold::Hand || H == EHold::Pull; }
	inline FHand Off(FHand H) { return SpaceDaily::Mirror(H); }

	/** A sack hangs over the shoulder: where a point along it goes when it is bent so much (0 to 1), and which way its skin looks there.
	 * Tight over the top, and from there straight down before and behind. (Seventy degrees were not down: the ends stood off chest and back like a bent pipe.) */
	constexpr double SackRound = 11., SackHangs = 1.5;
	constexpr double BarOut = 22.; // the push bar, back from the pallet's edge: room for the feet
	inline void Drape(double Along, double Bent, double& OutAlong, double& OutUp, double& OutTurn)
	{
		if (Bent <= .002) { OutTurn = 0.; OutAlong = Along; OutUp = 0.; return; }
		const double R = SackRound/Bent, Way = Along < 0. ? -1. : 1., Far = std::abs(Along), Arc = SackRound*SackHangs, Round = std::min(Far, Arc)/R, Rest = std::max(0., Far-Arc);
		OutTurn = Way*Round;
		OutAlong = Way*(R*std::sin(Round)+Rest*std::cos(Round));
		OutUp = -R*(1.-std::cos(Round))-Rest*std::sin(Round);
	}

	inline bool bParcelLow = true; // (off with -PriorParcelLow: under the arm, not on a shelf the arm has to climb round)
	inline const FLoad& LoadOf(ELoad Id)
	{
		static const struct FTable
		{
			FLoad Of[static_cast<int>(ELoad::Count)];
			FTable()
			{
				const FVec Out{.80,-.55,-.25}; // (elbows out, clear of the sides of a wide thing)
				// Flat on the sides near the bottom, then the fingers go round under the edge as soon as there is room.
				const auto Sides = [&](FLoad& L, double Up)
				{
					L.Pick[1] = On({.5*L.Wide,-.06*L.Deep,Up}, {-.05,.62,-.78}, {-1.,0.,-.05}, .12, Out);
					L.Keep[1] = On({.5*L.Wide-.6,.02*L.Deep,1.2}, {-.10,.97,-.10}, {-.80,0.,.60}, .30, Out);
					L.Pick[0] = Off(L.Pick[1]); L.Keep[0] = Off(L.Keep[1]);
				};
				// Hooked into a handle: the arms stay long and the load hangs from them.
				const auto Handles = [&](FLoad& L, double Up, double Stands)
				{
					L.Pick[1] = On({.5*L.Wide+Stands,0.,Up}, {-.10,.22,-.97}, {-1.,0.,0.}, .82, Out);
					L.Keep[1] = On({.5*L.Wide+Stands,0.,Up}, {-.10,.62,-.78}, {-1.,0.,0.}, .84, Out);
					L.Pick[0] = Off(L.Pick[1]); L.Keep[0] = Off(L.Keep[1]);
				};
				FLoad& P = Of[int(ELoad::Parcel)]; P = {"a parcel", 34., 22., 18., 3., EHold::Hip, 126.};
				Sides(P, 7.);
				// (On the hip it is turned a quarter: its near side looks outward, its right end ahead.)
				P.Keep[1] = On({6.,-.5*P.Deep-.1,2.5}, {.80,.05,-.60}, {0.,.92,.36}, .26, {.98,-.12,.16});
				P.Keep[0] = FHand{}; P.Under = On({-.35*P.Wide,-.5*P.Deep+3.,-.2}, {.45,.89,0.}, {0.,0.,1.}, .18, {-.6,-.4,-.7});
				FLoad& C = Of[int(ELoad::Carton)]; C = {"a carton", 44., 34., 30., 9., EHold::Hug, 112.};
				Sides(C, 8.);
				FLoad& T = Of[int(ELoad::Tote)]; T = {"a transport box", 50., 35., 30., 14., EHold::Low, 98.};
				Handles(T, 24., .6);
				FLoad& K = Of[int(ELoad::Crate)]; K = {"a heavy crate", 56., 40., 36., 27., EHold::Low, 76.};
				Handles(K, 25., 3.4);
				FLoad& S = Of[int(ELoad::Case)]; S = {"a case on the shoulder", 52., 28., 24., 12., EHold::Shoulder, 106.};
				Sides(S, 7.);
				S.Keep[1] = On({9.,-.5*S.Deep-.1,6.}, {.34,.06,.94}, {0.,1.,0.}, .20, {.62,.55,-.62});
				S.Keep[0] = FHand{}; S.Under = On({-.35*S.Wide,-.5*S.Deep+3.,-.2}, {.45,.89,0.}, {0.,0.,1.}, .16, {-.5,-.2,-.8});
				FLoad& B = Of[int(ELoad::Sack)]; B = {"a sack", 74., 28., 17., 20., EHold::Drape, 96.};
				B.Pick[1] = On({.45*B.Wide,-.14*B.Deep,B.High-3.}, {-.35,.45,-.82}, {-.80,.10,-.55}, .72, Out); B.Pick[0] = Off(B.Pick[1]);
				B.Keep[1] = On({}, {}, {}, .45, {.60,.45,-.70}); // (worked out with the bend: HoldOnSack)
				B.Keep[0] = FHand{}; B.Under = On({-.26*B.Wide,-.5*B.Deep+4.,-.2}, {.45,.89,0.}, {0.,0.,1.}, .22, {-.5,-.2,-.8});
				// Floats a hand's breadth off the ground and is pushed by a bar: the weight is what of it they feel.
				FLoad& G = Of[int(ELoad::Pallet)]; G = {"a floating pallet", 80., 112., 100., 9., EHold::Push, 92.};
				G.Pick[1] = G.Keep[1] = On({19.,-.5*G.Deep-BarOut,98.}, {-.10,.78,-.45}, {0.,.45,-.89}, .80, {.75,-.60,-.30});
				G.Pick[0] = G.Keep[0] = Off(G.Pick[1]);
				// Two carry it between them, each with the inner hand on the bar at one end. (What each has of it.)
				FLoad& U = Of[int(ELoad::Trunk)]; U = {"a long trunk between two", 112., 40., 36., 9., EHold::Side, 94.};
				U.Pick[1] = U.Keep[1] = On({-.5*U.Wide-4.2,0.,29.}, {.04,.20,-.97}, {-1.,0.,-.04}, .86, {.86,-.50,-.10});
				U.Pick[0] = U.Keep[0] = FHand{};
				// A toolbox: one hand on the bar along its top, taken up across them and turned to go beside the leg.
				FLoad& H = Of[int(ELoad::Kit)]; H = {"a toolbox", 46., 21., 27., 13., EHold::Hand, 112.};
				H.Pick[1] = H.Keep[1] = On({0.,0.,25.4}, {0.,.04,-1.}, {0.,-1.,-.04}, .88, {.80,-.58,-.10});
				H.Pick[0] = H.Keep[0] = FHand{};
				// The pallet again, drawn along by its bar with one hand behind them.
				FLoad& D = Of[int(ELoad::Tow)]; D = G; D.Words = "a floating pallet behind them"; D.Hold = EHold::Pull; D.Pace = 96.;
				D.Pick[1] = D.Keep[1] = On({-21.,-.5*D.Deep-BarOut,98.6}, {.06,.42,-.90}, {0.,.90,.42}, .82, {.72,-.10,-.69});
				D.Pick[0] = D.Keep[0] = FHand{};
			}
		} Table;
		const int At = static_cast<int>(Id);
		static const FLoad Low = [&]
		{
			FLoad P = Table.Of[static_cast<int>(ELoad::Parcel)]; P.Deep = 18.;
			P.Keep[1] = On({3.,-.5*P.Deep-.1,1.}, {.34,.22,-.90}, {0.,.95,.30}, .46, {0.,-.71,.71});
			P.Under = On({-.35*P.Wide,-.5*P.Deep+3.,-.2}, {.45,.89,0.}, {0.,0.,1.}, .18, {-.6,-.4,-.7});
			return P;
		}();
		if (bParcelLow && Id == ELoad::Parcel) { return Low; }
		return Table.Of[At > 0 && At < static_cast<int>(ELoad::Count) ? At : 0];
	}

	/** The hand on the front end of a sack, wherever its bend has that. */
	inline FHand HoldOnSack(const FLoad& B, double Bent)
	{
		double Along, Up, Turn;
		Drape(.33*B.Wide, Bent, Along, Up, Turn);
		const FVec Skin{std::sin(Turn), 0., std::cos(Turn)}, Down{std::cos(Turn), 0., -std::sin(Turn)};
		return On(FVec{Along,-3.,Up+.5*B.High}+Skin*(.46*B.High), Down*-.45+FVec{0.,.9,0.}, Skin*-1., .42, B.Keep[1].Pole);
	}

	/** A body on its feet, empty-handed: the measures a lift needs. */
	struct FStand
	{
		FVec Hip{0.,0.,94.};       // the middle of the hip joints, over the soles
		FVec Neck{0.,-1.,50.};     // from there to the middle of the shoulders
		double Half = 17.5;        // from the middle to a shoulder joint
		double Arm = 55., Leg = 84.;
		double Weighs = 74.;
	};

	/** What the body and the load are to do this instant. The place where it stands is the caller's, in the person's own directions. */
	/** Somebody who really lifted such a thing, walked with it and set it down. Seconds of each clip; the names as in SpaceDailyTakes.h. */
	struct FLoadTake
	{
		ELoad Load = ELoad::None;
		const char *Lift = nullptr, *Walk = nullptr, *Set = nullptr, *Hold = nullptr; // (hold: standing with it)
		double Grip = 1., Up = 2.;  // of the lift: the hands have it; it is where it is carried
		double Down = 1.;           // of the setting down: it stands, and the hands let go
		double Ahead = 52.;         // from between their feet to the middle of it, as it stood
		double From = 0., To = 0.;  // how high its underside was where they took it, and where they set it
		double LiftLong = 0., SetLong = 0.; // filled in by the game once the clips are there
		unsigned Has = 0;           // 1 lift, 2 walk, 4 set, 8 standing with it
	};
	inline FLoadTake* LoadTakes(int& Count)
	{
		static FLoadTake Table[] = {
			// (One man's lifts and one man's walk for all three: CMU motion capture database. His palms were 40 cm up, so the thing stood on something low.)
			{ELoad::Tote, "Acts/MH_Box_Lift", "Acts/MH_Box_Walk", "Acts/MH_Box_Set", "Acts/MH_Box_Hold", .97, 1.63, 1.13, 40.8, 16., 19.},
			{ELoad::Crate, "Acts/MH_Box_Lift", "Acts/MH_Box_Walk", "Acts/MH_Box_Set", "Acts/MH_Box_Hold", .97, 1.63, 1.13, 40.8, 15., 18.},
			{ELoad::Carton, "Acts/MH_Box_Lift", "Acts/MH_Box_Walk", "Acts/MH_Box_Set", "Acts/MH_Box_Hold", .97, 1.63, 1.13, 40.8, 32., 35.},
		};
		Count = static_cast<int>(sizeof(Table)/sizeof(Table[0]));
		return Table;
	}
	inline const FLoadTake* LoadTakeOf(ELoad Load)
	{
		int Count = 0;
		const FLoadTake* All = LoadTakes(Count);
		for (int I = 0; I < Count; ++I) { if (All[I].Load == Load && All[I].Has) { return All+I; } }
		return nullptr;
	}

	struct FWant
	{
		ELoad Load = ELoad::None;
		bool bMirrored = false;
		double Weight = 0.;        // of all this over whatever else the body does
		double Bow = 0., Knees = 0.; // how far the back and the legs are on their way down to it, 0 to 1
		double Up = 0.;            // 0 it stands, 1 it is where it is carried
		double Take[2] = {0.,0.};  // the hands, on their way to it
		double Slide[2] = {0.,0.}; // and from the hold it is lifted by to the one it is carried by
		bool bHas = false;         // it is theirs: off its place
		FVec Foot[2];              // each foot, against where it stood (left first)
		double Splay = 0.;         // toes out
		double Hoist = 0.;         // a jerk upward to get a better hold, cm
		double Dip = 0.;           // the knees give, cm
		SpaceDaily::FBody Body;    // on top of all that: a glance, a turn, a sway
		/** The captured clip under it: 1 lifting, 2 walking or standing with it, 3 setting down; how much of it is asked for, and where it is. */
		struct FClip { int Kind = 0; double Share = 0., At = 0.; } Clip, Old; // (Old: the one before, below it while it comes in)
		double Lower = 0.; // how much lower than in the clip the thing stands
		bool On() const { return Weight > .001 && Load != ELoad::None; }
	};

	/** How far down for it, worked out from the arms: no lower than they need. */
	struct FReachDown { double Lean = 0., Drop = 0.; };

	/** The hips go back as the back goes down, so that the weight stays over the feet; a load ahead asks for more of it. */
	inline double HipsBack(double Lean, double Drop, double Load) { return 22.*std::sin(std::max(Lean, 0.))+.10*Drop+Load; }

	inline FVec Shoulders(const FStand& S, double Lean, double Drop)
	{
		const double Sin = std::sin(Lean), Cos = std::cos(Lean);
		return {S.Hip.X, S.Hip.Y-HipsBack(Lean, Drop, 0.)+S.Neck.Y*Cos+S.Neck.Z*Sin, S.Hip.Z-Drop+S.Neck.Z*Cos-S.Neck.Y*Sin};
	}

	inline FReachDown DownTo(const FStand& S, const FLoad& L, const FVec& At, double Yaw)
	{
		// A light thing is stooped for, a heavy one squatted for: back straight, hips low.
		const double Heavy = std::clamp((L.Mass-3.)/14., 0., 1.);
		const double LeanMost = Mix(1.18, .92, Heavy), DropMost = Mix(30., 50., Heavy);
		const auto Far = [&](double Much)
		{
			// (The back begins, the knees follow; the last of it is both.)
			const double Lean = LeanMost*Much, Drop = DropMost*std::pow(Much, 1.25);
			const FVec Mid = Shoulders(S, Lean, Drop);
			double Most = 0.;
			for (int I = OneHand(L.Hold) ? 1 : 0; I < 2; ++I)
			{
				const FVec P = L.Pick[I].At, W{P.X*std::cos(Yaw)-P.Y*std::sin(Yaw), P.X*std::sin(Yaw)+P.Y*std::cos(Yaw), P.Z};
				const FVec Wrist = At+W+FVec{0.,-3.,6.}; // (about where the wrist is for a palm there)
				Most = std::max(Most, (Wrist-(Mid+FVec{(I ? 1. : -1.)*S.Half,0.,0.})).Size());
			}
			return Most;
		};
		// The least that will do. (For something up on a shelf going down only takes them away from it: then as near as they get.)
		constexpr int Steps = 23;
		const double Reach = .93*S.Arm;
		double Low = 0., High = 0., Best = Far(0.);
		for (int I = 1; I <= Steps && Best > Reach; ++I)
		{
			const double Much = 1.15*I/Steps, Is = Far(Much);
			if (Is < Best-.02) { Best = Is; Low = 1.15*(I-1)/Steps; High = Much; }
		}
		if (High > 0. && Best <= Reach) { for (int I = 0; I < 10; ++I) { const double Mid = .5*(Low+High); (Far(Mid) > Reach ? Low : High) = Mid; } }
		return {LeanMost*High, DropMost*std::pow(High, 1.25)};
	}

	/** The trunk and the feet for it. */
	struct FBodyNow
	{
		double Lean = 0., Drop = 0., Back = 0., Turn = 0., Side = 0., Nod = 0., Look = 0., Tilt = 0.;
	};

	constexpr double TowBack = 43.; // the bar behind their hips, while they draw it

	/** How far from the middle of it they stand to take it up or set it down: room for the knees. */
	inline double StandOff(const FLoad& L)
	{
		int Count = 0;
		const FLoadTake* All = LoadTakes(Count);
		for (int I = 0; I < Count; ++I) { if (All[I].Has&1u && &LoadOf(All[I].Load) == &L) { return All[I].Ahead; } }
		return L.Hold == EHold::Side ? .5*L.Wide+30. : L.Hold == EHold::Push ? .5*L.Deep+BarOut+33. : L.Hold == EHold::Pull ? .5*L.Deep+BarOut+TowBack : .5*L.Deep+31.+5.*std::clamp((L.Mass-8.)/18., 0., 1.); }

	/** They stand this far behind the middle of a trunk to take it up: the hand goes down beside the knee, not behind it. */
	constexpr double TrunkAhead = 11.;

	/** How high two have a trunk between them: it hangs from their arms, so it comes up as their shoulders do. */
	inline double TrunkHigh(const FWant& W)
	{
		if (!W.bHas) { return 0.; }
		const FLoad& L = LoadOf(ELoad::Trunk);
		const FStand S;
		const FReachDown Down = DownTo(S, L, {StandOff(L),TrunkAhead,0.}, 0.);
		const double Low = Shoulders(S, Down.Lean, Down.Drop).Z, High = Shoulders(S, 0., 0.).Z, Is = Shoulders(S, Down.Lean*W.Bow, Down.Drop*W.Knees).Z;
		return 60.*std::clamp((Is-Low)/std::max(High-Low, 1.), 0., 1.)*Ease(W.Up/.12);
	}

	/** How far ahead of the hips the middle of the load is carried. */
	inline double AheadOf(const FLoad& L) { return .5*L.Deep+(L.Hold == EHold::Low ? 17.5 : 16.); }

	inline FBodyNow BodyFor(const FStand& S, const FWant& W, const FVec& At, double Yaw, bool bWalking, double Strides = 0.)
	{
		const FLoad& L = LoadOf(W.Load);
		const FReachDown Down = DownTo(S, L, W.bMirrored ? FVec{-At.X,At.Y,At.Z} : At, W.bMirrored ? -Yaw : Yaw);
		const double Sign = W.bMirrored ? -1. : 1., Share = L.Mass/(S.Weighs+L.Mass), Up = Ease(W.Up);
		FBodyNow B;
		// Held out ahead it pulls them forward: they lean back against it. On one side, to the other.
		const bool bFront = L.Hold == EHold::Low || L.Hold == EHold::Hug;
		const double Against = L.Hold == EHold::Push ? .17 : bFront ? -.38*Share*AheadOf(L)/20.5 : L.Hold == EHold::Hip || L.Hold == EHold::Hand ? 0. : L.Hold == EHold::Pull ? .10 : .05;
		B.Lean = Down.Lean*W.Bow+(W.bHas ? Against*Up : 0.)+W.Body.Lean;
		B.Drop = Down.Drop*W.Knees+W.Dip*(1.-.5*Strides)+(W.bHas ? 9.*Share*Up*(1.-.7*Strides) : 0.); // (Strides: on the way legs carry a load nearly straight. Two or three centimetres made it a crouch of forty degrees.)
		B.Back = HipsBack(Down.Lean*W.Bow, Down.Drop*W.Knees, W.bHas ? 9.*Share*(1.-Up)*(bFront ? 1. : .6) : 0.)-(W.bHas && bFront ? 11.*Share*Up : 0.);
		const double Aside = L.Hold == EHold::Hip ? 1.4 : L.Hold == EHold::Shoulder ? 1.5 : L.Hold == EHold::Drape ? 2.1 : L.Hold == EHold::Side ? 2.6 : L.Hold == EHold::Hand ? 2.9 : 0.;
		B.Side = Sign*(W.Body.Side-(W.bHas ? Aside*Up : 0.));
		B.Turn = Sign*(W.Body.Turn+(W.bHas && L.Hold == EHold::Pull ? -.13*Up : 0.));
		B.Tilt = Sign*(W.Body.Tilt-(W.bHas && (L.Hold == EHold::Shoulder || L.Hold == EHold::Drape) ? .20*Up : W.bHas && L.Hold == EHold::Hand ? -.06*Up : 0.));
		B.Look = Sign*W.Body.Glance;
		// Bent down they look at it, not at their own feet: the neck gives back part of the bow.
		B.Nod = W.Body.Nod-.30*std::max(0., B.Lean)-.55*std::min(0., B.Lean);
		const double K = Ease(W.Weight);
		for (double* V : {&B.Lean, &B.Drop, &B.Back, &B.Side, &B.Turn, &B.Tilt, &B.Look, &B.Nod}) { *V *= K; }
		if (bWalking) { B.Drop = std::min(B.Drop, 6.); }
		return B;
	}

	/** Where the load is and how it lies: from the place it stands, hanging from the shoulders as the legs bring it up, to where it is carried. */
	struct FLoadNow { FAxes At; double Bent = 0.; };

	inline FAxes TurnedLoad(const FVec& O, double Yaw, double Pitch, double Roll)
	{
		// Yaw: its right end goes ahead. Pitch: its top comes back towards them. Roll: its top goes to their right.
		FAxes A;
		const auto Way = [&](FVec V)
		{
			V = {V.X*std::cos(Yaw)-V.Y*std::sin(Yaw), V.X*std::sin(Yaw)+V.Y*std::cos(Yaw), V.Z};
			V = {V.X, V.Y*std::cos(Pitch)-V.Z*std::sin(Pitch), V.Y*std::sin(Pitch)+V.Z*std::cos(Pitch)};
			return FVec{V.X*std::cos(Roll)+V.Z*std::sin(Roll), V.Y, -V.X*std::sin(Roll)+V.Z*std::cos(Roll)};
		};
		A.O = O; A.X = Way({1.,0.,0.}); A.Y = Way({0.,1.,0.}); A.Z = Way({0.,0.,1.});
		return A;
	}

	/** The hands for it, for SpaceDaily::FSolver: the load is the "work". */
	inline FShown HandsFor(const FWant& W, double Bent)
	{
		const FLoad& L = LoadOf(W.Load);
		FShown Out;
		Out.Act = SpaceDaily::EAct::None; Out.Weight = W.Weight;
		for (int I = 0; I < 2; ++I)
		{
			const int Of = W.bMirrored ? 1-I : I; // (whose part this hand plays)
			FHand Pick = L.Pick[Of], Keep = L.Hold == EHold::Drape && Of == 1 ? HoldOnSack(L, Bent) : L.Keep[Of];
			if (W.bMirrored) { Pick = SpaceDaily::Mirror(Pick); Keep = SpaceDaily::Mirror(Keep); }
			SpaceDaily::FReach& R = Out.Hand[I];
			if (W.Take[Of] < 1.) { R.From = FHand{}; R.To = Pick; R.T = W.Take[Of]; }
			else if (Keep.In != EFrame::Hang) { R.From = Pick; R.To = Keep; R.T = W.Slide[Of]; }
			else
			{
				// Under it as it turns, and away once it lies.
				const FHand Under = W.bMirrored ? SpaceDaily::Mirror(L.Under) : L.Under;
				const bool bAway = W.Slide[Of] > .5;
				R.From = bAway ? Under : Pick; R.To = bAway ? FHand{} : Under; R.T = Ease(bAway ? 2.*W.Slide[Of]-1. : 2.*W.Slide[Of]);
			}
		}
		return Out;
	}

	/** Knees: where they are now, left first; the load keeps ahead of them. */
	inline FLoadNow LoadFor(const FStand& S, const FWant& W, const FVec& At, double Yaw, const FBones& Bones, const FVec (&Knee)[2], double Lean, const FVec& Held = {}, double Own = 0.)
	{
		const FLoad& L = LoadOf(W.Load);
		FLoadNow Out;
		// (Between two, or behind one, it is where they have led it: the caller's.)
		if (!W.bHas || L.Hold == EHold::Side || L.Hold == EHold::Pull) { Out.At = TurnedLoad(At, Yaw, 0., 0.); return Out; }
		if (L.Hold == EHold::Push)
		{
			// Before them on its own field, and it does not sway with their hips.
			const double Has = Ease(W.Up);
			Out.At = TurnedLoad(Mix(At, FVec{0.,StandOff(L),0.}, Has)+FVec{0.,0.,7.*Has}, Yaw*(1.-Has), 0., 0.);
			return Out;
		}
		const double Sign = W.bMirrored ? -1. : 1.;
		const FReachDown Down = DownTo(S, L, W.bMirrored ? FVec{-At.X,At.Y,At.Z} : At, W.bMirrored ? -Yaw : Yaw);
		const FVec Mid = (Bones.Shoulder[0]+Bones.Shoulder[1])*.5, Hip = Bones.Hip.O;
		const FVec Hangs = Mid+(At-Shoulders(S, Down.Lean, Down.Drop));
		// (The body is never quite where the sum has it: from its own place it goes over to the shoulders in the first of the way.)
		FVec P = Mix(At, Hangs, Ease(W.Up/.22));
		const double Arms = Ease((W.Up-.30)/.70);
		double Turned = 0., Pitch = 0., Roll = 0.;
		FVec Goes;
		switch (L.Hold)
		{
		case EHold::Low:
			// The arms all but straight, the load before the thighs.
			Goes = {Hip.X, Hip.Y+AheadOf(L), Mid.Z-.90*S.Arm-L.Pick[1].At.Z+4.};
			Pitch = -.5*Lean;
			break;
		case EHold::Hug:
			Goes = {Hip.X, Hip.Y+AheadOf(L), Hip.Z+4.};
			Pitch = -.8*Lean;
			break;
		case EHold::Hip:
			Goes = {Hip.X+Sign*((bParcelLow ? 16. : 16.8)+.5*L.Deep), Hip.Y+2., Hip.Z+(bParcelLow ? -4.5 : 4.5)};
			Turned = Sign*1.5707963; Roll = Sign*-.06;
			break;
		case EHold::Hand:
			// Straight down from the shoulder and clear of the thigh, its length along the way they go.
			{
				const FVec& Joint = Bones.Shoulder[W.bMirrored ? 0 : 1];
				Goes = {Hip.X+Sign*(21.5+.5*L.Deep), Hip.Y+2., 0.};
				const double Aside = std::min(std::abs(Goes.X-Joint.X), 30.), Long = .955*(Bones.Upper+Bones.Fore);
				Goes.Z = Joint.Z-std::sqrt(Long*Long-Aside*Aside)-7.5-L.Pick[1].At.Z;
			}
			Turned = Sign*-1.5707963; Roll = Sign*.03;
			break;
		default:
			Goes = Bones.Shoulder[W.bMirrored ? 0 : 1]+FVec{Sign*(L.Hold == EHold::Drape ? 6. : 7.), L.Hold == EHold::Drape ? 1.5 : 4., L.Hold == EHold::Drape ? 5. : 6.2};
			Turned = Sign*1.5707963; Pitch = L.Hold == EHold::Drape ? 0. : -.10;
			break;
		}
		if (L.Hold == EHold::Low || L.Hold == EHold::Hug || L.Hold == EHold::Hand)
		{
			// Before a table or a shelf they have it up already when they get there, and it comes off one level before it comes down.
			const double Off = std::sqrt(At.X*At.X+At.Y*At.Y)-StandOff(L), Close = 1.-Ease((Off-16.)/46.), High = std::min(At.Z+3.5, Mid.Z-(L.Hold == EHold::Hug ? 24. : 14.)-L.Pick[1].At.Z*(L.Hold == EHold::Hug ? .2 : 1.));
			Goes.Z = Mix(Goes.Z, std::max(Goes.Z, High), At.Z > 30. ? Close : 0.);
		}
		if (L.Hold == EHold::Shoulder || L.Hold == EHold::Drape)
		{
			// Up before the chest and then over, not through the arm.
			const FVec Before = {Hip.X+Sign*22., Hip.Y+.5*L.Deep+17., Mid.Z-3.};
			P = Mix(Mix(P, Before, Arms), Mix(Before, Goes, Arms), Arms);
			P.Z += 5.*std::sin(3.14159265*std::clamp((W.Up-.62)/.38, 0., 1.));
			Out.Bent = L.Hold == EHold::Drape ? Ease((W.Up-.55)/.45) : 0.;
			Turned *= Ease((W.Up-.42)/.56);
		}
		else if (L.Hold == EHold::Hip || L.Hold == EHold::Hand)
		{
			const FVec Before = L.Hold == EHold::Hand ? FVec{Hip.X+Sign*22., Hip.Y+.5*L.Deep+22.+26.*std::clamp(1.6*W.Knees, 0., 1.), Goes.Z+4.} : FVec{Hip.X+Sign*6., Hip.Y+.5*L.Deep+17., Hip.Z+9.};
			P = Mix(Mix(P, Before, Arms), Mix(Before, Goes, Arms), Arms);
			Turned *= Ease((W.Up-.45)/.52);
		}
		else { P = Mix(P, Goes, Arms); }
		P.Z += W.Hoist;
		if (Own > 0.)
		{
			// Somebody carried such a thing: it goes where their hands went with it, and leaves its place or comes to it on the way.
			P = Mix(P, Mix(At, Held-FVec{0.,L.Pick[1].At.Y,L.Pick[1].At.Z}, Ease(W.Up/.6)), Own);
			// (Theirs was not as deep: clear of the belly.)
			P.Y += Own*std::max(0., Hip.Y+.5*L.Deep+13.5-P.Y)*Ease((W.Up-.4)/.5);
			Pitch *= 1.-Own; Turned *= 1.-Own;
		}
		const double Lies = Yaw*(1.-Ease(W.Up/.6))+Turned;
		if (L.Hold == EHold::Low || L.Hold == EHold::Hug || L.Hold == EHold::Hand || W.Up < .5)
		{
			// Not through the knees on the way, nor through the thighs of somebody walking.
			const double Half = .5*L.Deep*std::abs(std::cos(Lies))+.5*L.Wide*std::abs(std::sin(Lies)), Wide = .5*L.Wide*std::abs(std::cos(Lies))+.5*L.Deep*std::abs(std::sin(Lies));
			double Near = P.Y;
			for (const FVec& K : Knee)
			{
				const double Over = std::clamp((Wide+7.-std::abs(K.X-P.X))/6., 0., 1.);
				// Along the thigh, as far as the load covers it.
				for (int I = 0; I <= 4; ++I)
				{
					const FVec T = Mix(K, Hip+FVec{K.X > Hip.X ? 9. : -9.,0.,0.}, I*.25);
					const double In = std::clamp((P.Z+L.High+5.-T.Z)/6., 0., 1.)*std::clamp((T.Z-P.Z+8.)/6., 0., 1.);
					Near = std::max(Near, Mix(P.Y, T.Y+Half+8.4-I*.2, Over*In));
				}
			}
			// (But never further off than the arms are long. And where it stands it stands: the feet were set for that.)
			const double Dz = Mid.Z-(P.Z+L.Pick[1].At.Z+6.), Dx = std::abs(L.Pick[1].At.X)-S.Half, Long = .965*S.Arm;
			Near = std::max(P.Y, std::min(Near, Mid.Y+std::sqrt(std::max(0., Long*Long-Dz*Dz-Dx*Dx))-L.Pick[1].At.Y+2.));
			P.Y = Mix(P.Y, Near, Ease(W.Up/.18));
		}
		if (L.Hold != EHold::Low && L.Hold != EHold::Hug && W.Up > .3)
		{
			// Turned on its way it keeps clear of the belly, and beside the head.
			const double C = std::abs(std::cos(Lies)), N = std::abs(std::sin(Lies)), HalfX = .5*(L.Wide*C+L.Deep*N), HalfY = .5*(L.Wide*N+L.Deep*C);
			const double Level = std::clamp((P.Z+.5*L.High-Hip.Z)/std::max(Mid.Z-Hip.Z, 1.), 0., 1.), Front = Mix(Hip.Y, Mid.Y, Level)+13.;
			const double Beside = std::clamp((HalfX+15.5-std::abs(P.X-Hip.X))/7., 0., 1.), Under = std::clamp((Mid.Z+4.-P.Z)/6., 0., 1.);
			P.Y = Mix(P.Y, std::max(P.Y, Front+HalfY), Beside*Under);
			const double High = std::clamp((P.Z+L.High-Mid.Z-6.)/6., 0., 1.), Level2 = std::clamp((HalfY+13.-std::abs(P.Y-Mid.Y-6.))/6., 0., 1.);
			P.X = Mix(P.X, Mid.X+Sign*std::max(Sign*(P.X-Mid.X), HalfX+10.5), High*Level2);
		}
		Out.At = TurnedLoad(P, Lies, Pitch*Arms, Roll*Arms);
		// It comes to the arms where they would not reach: nothing hangs in the air beyond a hand.
		const FShown Hands = HandsFor(W, Out.Bent);
		const double Much = Ease(W.Up/.12);
		for (int Pass = 0; Pass < 4; ++Pass)
		{
			for (int I = 0; I < 2; ++I)
			{
				const SpaceDaily::FReach& R = Hands.Hand[I];
				if (R.From.In == EFrame::Hang || R.To.In == EFrame::Hang) { continue; }
				// (The hand that is about to leave asks for less and less.)
				const int Of = W.bMirrored ? 1-I : I;
				const double Asks = L.Keep[Of].In == EFrame::Hang ? 1.-Ease(W.Slide[Of]/.30) : 1.;
				const auto Wrist = [&](const FHand& H) { return Out.At.At(H.At)-Out.At.Way(H.Finger.Unit()*SpaceDaily::PalmAhead+H.Palm.Unit()*SpaceDaily::PalmOut)*Bones.Span; };
				const FVec To = Mix(Wrist(R.From), Wrist(R.To), R.T)-Bones.Shoulder[I];
				const double Over = To.Size()-.975*(Bones.Upper+Bones.Fore);
				if (Over > 0.) { Out.At.O = Out.At.O-To.Unit()*(Over*Much*Asks*(Pass < 2 ? .8 : 1.)); }
			}
		}
		return Out;
	}

	/** One person with one load, from looking at it to walking off without it. */
	class FCarrier
	{
	public:
		enum class EPhase : std::uint8_t { Idle, Look, Down, Grip, Lift, Hold, Eye, Lower, Let, Rise };

		const FWant& Now() const { return W; }
		EPhase Phase() const { return P; }
		bool Idle() const { return P == EPhase::Idle; }
		bool Holding() const { return P == EPhase::Hold; }
		/** The feet stay where they are. */
		bool Planted() const { return P != EPhase::Idle && P != EPhase::Hold; }
		double Stands = 1.e9; // how high its place is above their feet, from the caller
		double Pace() const { return LoadOf(W.Load).Pace*Mix(1.05, .93, Slow); }

		void Take(ELoad Load, std::uint32_t Seed)
		{
			*this = {};
			Dice = Seed*2654435761u+0x9e3779b9u; if (!Dice) { Dice = 1; }
			for (int I = 0; I < 4; ++I) { Roll(); }
			Slow = Roll(); Tempo = Mix(1.12, .88, Slow);
			W.Load = Load;
			const EHold Hold = LoadOf(Load).Hold;
			W.bMirrored = (Hold == EHold::Hip || Hold == EHold::Shoulder || Hold == EHold::Drape || Hold == EHold::Hand) && Roll() < .4;
			Phases(EPhase::Look, Mix(.55, 1.1, Roll()));
			Again = Hold == EHold::Push || OneHand(Hold) ? 1.e9 : 3.+5.*Roll();
		}
		/** They have it already: nobody saw them take it up. */
		void Has(ELoad Load, std::uint32_t Seed)
		{
			Take(Load, Seed);
			W.Weight = W.Up = 1.; W.bHas = true;
			for (int I = 0; I < 2; ++I) { W.Take[I] = W.Slide[I] = 1.; }
			Phases(EPhase::Hold, 1.e9);
		}
		void Put() { if (P == EPhase::Hold) { Phases(EPhase::Eye, Mix(.35, .7, Roll())); } }

		void Advance(double Dt, bool bWalking)
		{
			Dt = std::clamp(Dt, 0., .1);
			if (P == EPhase::Idle) { W.Weight = std::max(0., W.Weight-Dt/.4); return; }
			Clock += Dt*(P == EPhase::Hold ? 1. : Tempo); Since += Dt;
			Follow(Dt, bWalking);
			const FLoad& L = LoadOf(W.Load);
			const double Heavy = std::clamp((L.Mass-3.)/22., 0., 1.), T = std::clamp(Clock/For, 0., 1.);
			const double Wide = Mix(1.5, 7.5, Heavy);
			W.Body = {}; W.Dip = 0.; W.Hoist = 0.;
			switch (P)
			{
			case EPhase::Look:
				// The eyes first; then the feet are set, one after the other.
				W.Weight = 1.;
				W.Body.Nod = .34*Ease(T*1.6); W.Body.Lean = .05*Ease(T);
				Feet(Wide, T*For);
				if (T >= 1. && T*For >= .92)
				{
					const FLoadTake* Real = LoadTakeOf(W.Load);
					Taken = Real && Real->Has&1u && std::abs(Real->From-Stands-5.) < 20. ? Real : nullptr;
					Phases(EPhase::Down, Taken ? std::max(Taken->Grip-Holds, .3) : Mix(.72, 1.02, Heavy));
				}
				else if (T >= 1.) { For = .93; }
				break;
			case EPhase::Down:
				W.Body.Nod = Mix(.34, .20, Ease(T)); W.Body.Lean = .05*(1.-T);
				W.Bow = Ease(T/.94); W.Knees = Ease((T-.06)/.94);
				for (int I = 0; I < 2; ++I) { W.Take[I] = Taken ? Ease((Clock-For+.45)/.45) : Ease((T-(I == First ? .16 : .24))/.76); }
				if (T >= 1.) { W.Take[0] = W.Take[1] = 1.; Phases(EPhase::Grip, Taken ? Holds : Mix(.18, .42, Heavy)+.15*Roll()); }
				break;
			case EPhase::Grip:
				// They take the slack up: shoulders back a little before anything moves.
				W.Bow = 1.-.035*Ease(T)*Heavy; W.Knees = 1.; W.Body.Nod = Mix(.20, .06, Ease(T));
				if (T >= 1.) { W.bHas = true; Phases(EPhase::Lift, Taken ? std::max(Taken->Up-Taken->Grip, .3) : LiftTime(L)); }
				break;
			case EPhase::Lift:
				W.Up = T; Lifted(L, T, Heavy, false);
				W.Body.Nod = Mix(.06, 0., T);
				if (T >= 1.) { W.Up = 1.; Phases(EPhase::Hold, 1.e9); }
				break;
			case EPhase::Hold:
			{
				W.Bow = W.Knees = 0.; W.Up = 1.;
				const double In = Ease(Clock/.5);
				Feet(Mix(Wide, 0., bWalking ? 1. : Ease((Clock-.2)/.1)), Clock-.15);
				// Now and then a better hold: the knees give and the load is thrown up a hand's breadth and caught.
				if (Clock > Again && HoistAt < 0.) { HoistAt = 0.; }
				if (HoistAt >= 0.)
				{
					HoistAt += Dt/Mix(.62, .82, Heavy);
					const double H = HoistAt, Much = Mix(2.2, 5.2, Heavy);
					const auto Bell = [](double X, double M, double S) { const double D = (X-M)/S; return std::exp(-D*D); };
					W.Dip = (bWalking ? .55 : 1.)*Much*1.1*(Bell(H, .24, .13)+.45*Bell(H, .92, .13));
					W.Hoist = Much*(Bell(H, .58, .15)-.45*Bell(H, .24, .12)-.30*Bell(H, .94, .10));
					W.Body.Lean = -.045*Bell(H, .56, .2);
					if (H > 1.5) { HoistAt = -1.; Again = Clock+Mix(16., 7., Heavy)*Mix(.7, 1.5, Roll()); }
				}
				W.Body.Glance = In*.09*std::sin(Since*.47+Slow*6.); W.Body.Side = .12*std::sin(Since*.61);
				break;
			}
			case EPhase::Eye:
				W.Up = 1.; W.Body.Nod = .36*Ease(T*1.5);
				Feet(Wide, Clock);
				if (T >= 1. && Clock >= .92)
				{
					const FLoadTake* Real = LoadTakeOf(W.Load);
					Taken = Real && Real->Has&4u && std::abs(Real->To-Stands-5.) < 20. ? Real : nullptr;
					Phases(EPhase::Lower, Taken ? std::max(Taken->Down, .3) : LiftTime(L)*Mix(1.05, 1.2, Roll()));
				}
				else if (T >= 1.) { For = .93; }
				break;
			case EPhase::Lower:
				W.Up = 1.-T; Lifted(L, 1.-T, Heavy, true);
				W.Body.Nod = Mix(.36, .16, T);
				if (T >= 1.) { W.Up = 0.; W.Bow = W.Knees = 1.; W.bHas = false; Phases(EPhase::Let, Taken ? Holds : Mix(.20, .34, Heavy)); }
				break;
			case EPhase::Let:
				W.Bow = W.Knees = 1.; W.Body.Nod = .16;
				if (T >= 1.) { Phases(EPhase::Rise, Taken ? std::max(Taken->SetLong-Taken->Down-Holds, .8) : Mix(.80, 1.12, Heavy)); }
				break;
			case EPhase::Rise:
				W.Bow = 1.-Ease((T-.08)/.92); W.Knees = 1.-Ease(T/.90); W.Body.Nod = .16*(1.-Ease(T));
				for (int I = 0; I < 2; ++I) { W.Take[I] = std::min(W.Take[I], 1.-Ease(Taken ? (Clock-(I == First ? 0. : .05))/.45 : (T-(I == First ? 0. : .07))/.62)); if (W.Take[I] >= 1.) { W.Take[I] = .9999; } }
				Feet(Mix(Wide, 0., Ease((T-.7)/.02)), (T-.7)*For+.05);
				W.Weight = 1.-Ease((T-.72)/.28);
				if (T >= 1.) { const bool bM = W.bMirrored; W = {}; W.bMirrored = bM; P = EPhase::Idle; }
				break;
			default: break;
			}
		}

	private:
		static constexpr double Holds = .12; // the hands on it, before it moves and after

		/** The clip of whoever really did it keeps the time of the phases, so the sums above stay right where it is not shown. */
		void Follow(double Dt, bool bWalking)
		{
			const FLoadTake* Real = LoadTakeOf(W.Load);
			if (!Real && !W.Clip.Kind) { return; }
			const bool bLifts = Taken && (P == EPhase::Down || P == EPhase::Grip || P == EPhase::Lift), bSets = Taken && (P == EPhase::Lower || P == EPhase::Let || P == EPhase::Rise);
			const int Kind = bLifts ? 1 : bSets ? 3 : (P == EPhase::Hold || P == EPhase::Eye) && Real && Real->Has&10u ? 2 : 0;
			auto& C = W.Clip;
			// (Out in good time before the end: at the last frame they stand as they stand.)
			const bool bOut = bSets && P == EPhase::Rise && For-Clock < .45;
			if (C.Kind != Kind)
			{
				// (From one of theirs into another at once: by way of our own sums the box would bob.)
				if (Kind) { if (C.Share > .001) { W.Old = C; } C = {Kind, 0., Kind == 2 ? Slow*9. : 0.}; }
				else
				{
					C.Share -= Dt/.4; W.Old.Share -= Dt/.4;
					if (C.Share <= 0.) { C = {}; W.Old = {}; }
				}
			}
			else if (Kind) { C.Share = std::clamp(C.Share+(bOut ? -Dt : Dt)/.4, 0., 1.); }
			if (C.Share >= 1.) { W.Old = {}; }
			if (C.Kind == 2) { C.At += Dt; }
			if (W.Old.Kind == 2) { W.Old.At += Dt; }
			else if (W.Old.Kind == 1 && Real) { W.Old.At = std::min(W.Old.At+Dt*Tempo, std::max(Real->LiftLong-.04, 0.)); }
			W.Lower = bLifts ? Taken->From-Stands : bSets ? Taken->To-Stands : 0.;
			if (C.Kind == 1 && bLifts) { C.At = P == EPhase::Down ? std::min(Clock, For) : P == EPhase::Grip ? Taken->Grip-Holds+std::min(Clock, For) : Taken->Grip+std::min(Clock, For); }
			if (C.Kind == 3 && bSets) { C.At = std::min((P == EPhase::Lower ? 0. : P == EPhase::Let ? Taken->Down : Taken->Down+Holds)+std::min(Clock, For), std::max(Taken->SetLong-.04, 0.)); }
		}

		static double LiftTime(const FLoad& L)
		{
			const double Heavy = std::clamp((L.Mass-3.)/22., 0., 1.);
			return Mix(.92, 1.40, Heavy)+(L.Hold == EHold::Shoulder || L.Hold == EHold::Drape ? 2.05 : L.Hold == EHold::Hip ? .55 : L.Hold == EHold::Hand ? .35 : 0.);
		}

		void Lifted(const FLoad& L, double U, double Heavy, bool bDown)
		{
			// The legs do it while the back keeps its slope; then the back comes up; the arms come in last.
			const bool bHigh = L.Hold == EHold::Shoulder || L.Hold == EHold::Drape;
			const double Of = bHigh ? .62 : L.Hold == EHold::Hip ? .74 : .92;
			const double V = U/Of;
			W.Knees = 1.-Ease(bDown ? (V-.04)/.96 : V/Mix(.92, .78, Heavy));
			W.Bow = 1.-Ease(bDown ? V/.92 : (V-Mix(.02, .16, Heavy))/Mix(.98, .84, Heavy));
			if (!bDown) { W.Bow *= 1.-.035*Heavy; }
			const auto Bell = [](double X, double M, double S) { const double D = (X-M)/S; return std::exp(-D*D); };
			if (bHigh)
			{
				// A drive from the knees sends it up to the shoulder.
				W.Dip = 7.*Bell(U, .60, .08)+3.*Bell(U, .93, .06);
				W.Body.Turn = -.20*Bell(U, .74, .17); W.Body.Lean = -.07*Bell(U, .74, .13);
			}
			else if (!bDown) { W.Body.Lean = -.03*Heavy*Bell(U, .97, .10); }
			for (int I = 0; I < 2; ++I)
			{
				const bool bLeaves = L.Keep[I].In == EFrame::Hang;
				W.Slide[I] = bLeaves ? 0. : Ease(L.Hold == EHold::Shoulder ? (U-.50)/.36 : bHigh ? (U-.30)/.34 : L.Hold == EHold::Hip ? (U-.52)/.40 : (U-.16)/.34);
				if (bLeaves)
				{
					// (Under its own end of it, and away before the load goes over to the other side: held on to for longer, that arm went through the chest.)
					const double In = L.Hold == EHold::Hip ? .36 : .52, Out = In+.02, Gone = In+.22;
					W.Take[I] = 1.; W.Slide[I] = U < Out ? .5*std::clamp((U-.24)/(In-.24), 0., 1.) : .5+.5*std::clamp((U-Out)/(Gone-Out), 0., 1.);
				}
			}
		}

		void Feet(double Out, double T)
		{
			// First the one, then the other, each picked up and set.
			for (int I = 0; I < 2; ++I)
			{
				const double S = std::clamp((T-(I == First ? .06 : .44))/.36, 0., 1.);
				if (T < .02) { FootFrom[I] = W.Foot[I].X; }
				const double To = (I ? 1. : -1.)*Out;
				W.Foot[I] = {Mix(FootFrom[I], To, Ease(S)), 0., std::abs(To-FootFrom[I]) > .4 ? 2.6*std::sin(3.14159265*S) : 0.};
			}
			W.Splay = .30*std::min(1., std::abs(W.Foot[1].X)/7.5);
		}

		void Phases(EPhase To, double Lasts) { P = To; For = std::max(Lasts, .05); Clock = 0.; HoistAt = -1.; for (int I = 0; I < 2; ++I) { FootFrom[I] = W.Foot[I].X; } }
		double Roll() { Dice ^= Dice << 13; Dice ^= Dice >> 17; Dice ^= Dice << 5; return (Dice&0xffffffu)/double(0x1000000); }

		FWant W;
		const FLoadTake* Taken = nullptr; // this lift or this setting down goes by somebody's own
		EPhase P = EPhase::Idle;
		double Clock = 0., For = 1., Since = 0., Tempo = 1., Slow = .5, Again = 6., HoistAt = -1., FootFrom[2] = {0.,0.};
		int First = 1;
		std::uint32_t Dice = 1;
	};
}
