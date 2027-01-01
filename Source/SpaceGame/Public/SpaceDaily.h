#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// What people do with their hands when nobody is shooting: how a rifle is carried on a quiet watch, how a cup
// goes from the table to the mouth and back, wiping a counter, mending a panel, strolling with hands in pockets.
//
// An act is a list of steps. A step says where each hand is (on the body, at the mouth, on a surface, on the
// thing the other hand holds), how it is turned, what the trunk does, how long it lasts and what small movement
// goes on meanwhile. SpaceDailyActs.h has the acts, SpaceDailySolve.h turns a step into palms and elbows, and
// SpaceDailyPose.inl puts those on a skeleton. Every person has a tempo, an order and small habits of their own.
//
// Centimetres and radians, in a person's own directions: +X their right, +Y ahead, +Z up. No engine types:
// tested and previewed on its own.
namespace SpaceDaily
{
	struct FVec
	{
		double X = 0., Y = 0., Z = 0.;
		FVec operator+(const FVec& B) const { return {X+B.X, Y+B.Y, Z+B.Z}; }
		FVec operator-(const FVec& B) const { return {X-B.X, Y-B.Y, Z-B.Z}; }
		FVec operator*(double S) const { return {X*S, Y*S, Z*S}; }
		double Dot(const FVec& B) const { return X*B.X+Y*B.Y+Z*B.Z; }
		FVec Cross(const FVec& B) const { return {Y*B.Z-Z*B.Y, Z*B.X-X*B.Z, X*B.Y-Y*B.X}; }
		double Size() const { return std::sqrt(Dot(*this)); }
		FVec Unit(const FVec& Else = {0.,0.,1.}) const { const double L = Size(); return L > 1.e-6 ? *this*(1./L) : Else; }
	};

	inline double Ease(double T) { T = std::clamp(T, 0., 1.); return T*T*T*(10.+T*(6.*T-15.)); }
	inline double Mix(double A, double B, double T) { return A+(B-A)*T; }
	inline FVec Mix(const FVec& A, const FVec& B, double T) { return A+(B-A)*T; }

	/** What a hand's place is measured from. */
	enum class EFrame : std::uint8_t
	{
		Hang,  // wherever the clip has the arm
		Chest, // midway between the shoulders; goes with the trunk
		Mouth, // the lips; goes with the head
		Hip,   // midway between the hip joints; upright
		Work,  // the middle of the job: a table top, a counter, a panel, a floor hatch
		Rest,  // where this hand's own thing stands when it is put down
		Second, // where the second thing for the right hand stands
		Other, // the thing in the other hand, in its own directions
	};
	/** Which point of the hand, or of what it holds, goes there. */
	enum class EPoint : std::uint8_t
	{
		Palm, // Finger and Palm are the directions of the fingers and out of the palm
		Item, // the thing's own origin; Finger and Palm are its X and Z axes
		Rim,  // the near edge of a vessel; Finger and Palm as for the palm
		Tip,  // the business end of a tool or a morsel; Finger and Palm as for the palm
	};

	enum class EItem : std::uint8_t;
	struct FHand
	{
		EFrame In = EFrame::Hang;
		FVec At, Finger{0.,1.,0.}, Palm{0.,0.,-1.};
		double Close = .25;
		EPoint Point = EPoint::Palm;
		FVec Pole{0.,0.,0.}; // which way the elbow goes, on the chest's directions; zero for down, out and a little back
		EItem Held = EItem(0); // (none) where a hand sets out from: what it had hold of there, whatever it is given since
		double Index = -1.;    // the first finger by itself, held out to point; less than nothing: closed as far as the others
	};

	// Lean is forward, Turn to their right, Side the weight on the right foot (-1..1), Nod extra bow of the head,
	// Glance its turn to the right, Tilt its ear to the right shoulder, Stoop knees and hips bent (0..1; 1.3 is
	// down on their heels), Foot the right sole up behind them against a wall (0..1).
	struct FBody { double Lean = 0., Turn = 0., Side = 0., Nod = 0., Glance = 0., Tilt = 0., Stoop = 0., Foot = 0.; };
	inline FBody Mix(const FBody& A, const FBody& B, double T)
	{
		return {Mix(A.Lean,B.Lean,T), Mix(A.Turn,B.Turn,T), Mix(A.Side,B.Side,T), Mix(A.Nod,B.Nod,T), Mix(A.Glance,B.Glance,T), Mix(A.Tilt,B.Tilt,T), Mix(A.Stoop,B.Stoop,T), Mix(A.Foot,B.Foot,T)};
	}

	enum class EItem : std::uint8_t
	{
		None, Coffee, Tea, Mug, Glass, Bowl, Cloth, Pad, Board, Wrench, Scanner, // the project's own models
		Plate, Tray, Bottle, Flask, Broom, Torch, Toolbox, Bag, Sticks, Fork, Roll, Stylus, Driver, Lamp, Crate, // made at run time
		Gun, // whatever weapon is in the right hand already
		Grinder, Shield, Roller, Mop, Hose, Pan, Spatula, Knife, Slab, Hob, Pack, Takeout, // made at run time too (the slab and the hob only ever stand there)
		Count
	};

	/** How a thing lies in a hand: its origin and axes, in fingers / out of the palm / towards the thumb. */
	struct FGrip
	{
		FVec At, X{1.,0.,0.}, Z{0.,0.,1.};
		double Top = 0., Radius = 0.; // a vessel's rim
		FVec Tip;                     // along its own X and Z (Y unused)
		double Close = .6;
	};

	inline const FGrip& GripOf(EItem Item)
	{
		static const FGrip None;
		static const FGrip Coffee{{.5,.8,-5.8},{0.,1.,0.},{0.,0.,1.},13.05,3.23,{},.52};
		static const FGrip Tea{{.5,.8,-5.},{0.,1.,0.},{0.,0.,1.},10.8,4.11,{},.50};
		static const FGrip Mug{{.5,1.,-5.8},{0.,1.,0.},{0.,0.,1.},12.1,4.39,{},.50};
		static const FGrip Glass{{.5,.8,-8.5},{0.,1.,0.},{0.,0.,1.},18.7,3.91,{},.55};
		static const FGrip Bowl{{4.,4.5,1.5},{0.,1.,0.},{0.,0.,1.},4.5,8.6,{},.32};
		static const FGrip Cloth{{1.5,1.2,0.},{1.,0.,0.},{0.,-1.,0.},0.,0.,{},.18};
		static const FGrip Pad{{3.5,1.8,0.},{-.766,0.,.643},{0.,-1.,0.},0.,0.,{},.20};
		static const FGrip Board{{5.,1.7,2.},{.94,0.,.34},{0.,1.,0.},0.,0.,{},.30};
		static const FGrip Wrench{{.8,.9,8.},{.22,0.,.97},{0.,1.,0.},0.,0.,{17.,0.,0.},.88};
		static const FGrip Scanner{{5.5,.5,-2.5},{1.,0.,0.},{0.,0.,1.},0.,0.,{11.,0.,3.},.72};
		static const FGrip Plate{{8.5,1.4,0.},{1.,0.,0.},{0.,1.,0.},2.4,11.,{},.16};
		static const FGrip Tray{{5.,1.2,0.},{1.,0.,0.},{0.,1.,0.},2.,19.,{},.12};
		static const FGrip Bottle{{.5,2.6,-12.},{0.,1.,0.},{0.,0.,1.},29.,1.5,{0.,0.,29.},.62};
		static const FGrip Flask{{.5,2.2,-9.},{0.,1.,0.},{0.,0.,1.},21.,1.9,{0.,0.,21.},.62};
		static const FGrip Broom{{.6,.6,-118.},{-.7,-.7,0.},{0.,0.,1.},0.,0.,{0.,0.,0.},.86};
		static const FGrip Torch{{.8,.7,3.},{.86,0.,.50},{-.50,0.,.86},0.,0.,{21.,0.,3.},.84};
		static const FGrip Toolbox{{22.5,1.,0.},{0.,0.,1.},{-1.,0.,0.},0.,0.,{},.90};
		static const FGrip Bag{{34.,1.,0.},{0.,0.,1.},{-1.,0.,0.},0.,0.,{},.90};
		static const FGrip Sticks{{9.,2.2,3.},{0.,1.,0.},{.80,.32,-.50},0.,0.,{0.,0.,12.},.55};
		static const FGrip Fork{{7.5,2.,3.2},{0.,1.,0.},{.86,.22,-.46},0.,0.,{0.,0.,11.},.58};
		static const FGrip Roll{{6.,2.6,1.6},{.36,0.,.93},{-.93,0.,.36},0.,0.,{6.5,0.,.5},.46};
		static const FGrip Stylus{{8.,2.,2.4},{0.,1.,0.},{.72,.44,-.54},0.,0.,{0.,0.,7.},.60};
		static const FGrip Driver{{3.5,.8,2.4},{0.,1.,0.},{.82,0.,.57},0.,0.,{0.,0.,15.},.86};
		static const FGrip Lamp{{1.,.9,3.},{0.,1.,0.},{.62,0.,.78},0.,0.,{0.,0.,9.},.84};
		static const FGrip Crate{{14.4,21.5,-14.2},{0.,1.,0.},{-.6,0.,.8},29.,0.,{},.16};
		// (About how the rifle lies in the hand; the real mount replaces it where there is one.)
		static const FGrip Gun{{0.,0.,0.},{.98,.03,-.20},{.19,-.20,.96},0.,0.,{51.,0.,10.7},.86};
		static const FGrip Grinder{{.6,1.9,4.},{.30,0.,.95},{0.,1.,0.},0.,0.,{15.,0.,4.6},.84};
		static const FGrip Shield{{1.4,2.4,0.},{1.,0.,0.},{0.,0.,1.},0.,0.,{},.86};
		static const FGrip Roller{{3.,.9,2.2},{0.,1.,0.},{.80,0.,.60},0.,0.,{3.4,0.,25.},.86};
		static const FGrip Mop{{.6,.6,-118.},{-.7,-.7,0.},{0.,0.,1.},0.,0.,{0.,0.,0.},.86};
		static const FGrip Hose{{11.04,4.36,-10.13},{0.77,-0.43,0.48},{-0.62,-0.31,0.72},0.,0.,{},.74};
		static const FGrip Pan{{26.8,1.4,5.9},{.92,0.,.39},{-.39,0.,.92},0.,0.,{},.86};
		static const FGrip Spatula{{3.5,.8,2.4},{0.,1.,0.},{.86,0.,.51},0.,0.,{0.,0.,25.},.84};
		static const FGrip Knife{{1.,1.4,0.},{.34,0.,-.94},{.94,0.,.34},0.,0.,{2.6,0.,15.},.88};
		static const FGrip Pack{{2.,5.6,-7.},{0.,1.,0.},{0.,0.,1.},14.,5.,{},.40};
		static const FGrip Takeout{{.5,1.,-5.},{0.,1.,0.},{0.,0.,1.},10.,4.6,{},.48};
		switch (Item)
		{
		case EItem::Grinder: return Grinder; case EItem::Shield: return Shield; case EItem::Roller: return Roller; case EItem::Mop: return Mop;
		case EItem::Hose: return Hose; case EItem::Pan: return Pan; case EItem::Spatula: return Spatula; case EItem::Knife: return Knife;
		case EItem::Pack: return Pack; case EItem::Takeout: return Takeout;
		case EItem::Coffee: return Coffee; case EItem::Tea: return Tea; case EItem::Mug: return Mug; case EItem::Glass: return Glass;
		case EItem::Bowl: return Bowl; case EItem::Cloth: return Cloth; case EItem::Pad: return Pad; case EItem::Board: return Board;
		case EItem::Wrench: return Wrench; case EItem::Scanner: return Scanner; case EItem::Plate: return Plate; case EItem::Tray: return Tray;
		case EItem::Bottle: return Bottle; case EItem::Flask: return Flask; case EItem::Broom: return Broom; case EItem::Torch: return Torch;
		case EItem::Toolbox: return Toolbox; case EItem::Bag: return Bag; case EItem::Sticks: return Sticks; case EItem::Fork: return Fork;
		case EItem::Roll: return Roll; case EItem::Stylus: return Stylus; case EItem::Driver: return Driver; case EItem::Lamp: return Lamp;
		case EItem::Crate: return Crate; case EItem::Gun: return Gun;
		default: return None;
		}
	}

	/** The small movement that goes on while a step is held. R and L say which hand does it. */
	enum class EDo : std::uint8_t
	{
		Still, Sip, Bite, Stir, Wipe, Polish, Pour, Type, Tap, Write, Turn, Ratchet, Weld, Scan, Sweep, Speak, SpeakBoth, Drum, Brush, Scratch, Press, Fit, Shake, Rub, Slap,
		Grind, Heave, Paint, Buff, Coil, Mop, Toss, Chop, Pat, Jab, Swipe, HeadShake, Laugh, Clap, Tremble, Tally
	};

	/** What happens to the things in their hands as a step is reached. */
	enum EEvent : std::uint16_t
	{
		Nothing = 0,
		TakeR = 1, PutR = 2, GetR = 4, StowR = 8,    // off its resting place; back on it; out of a pocket; away again
		TakeL = 16, PutL = 32, GetL = 64, StowL = 128,
		SwapR = 256,                                  // (the right hand leaves its thing where it is and takes the second one)
		Pass = 512,                                   // both have hold of it: the other hand keeps it, and works from now on
	};

	enum class EWhen : std::uint8_t { Any, Speaking, Listening, OnFoot, Stood };

	struct FStep
	{
		FHand L, R;
		FBody Body;
		double Go, Least, Most;
		EDo Do = EDo::Still;
		bool DoLeft = false;
		std::uint16_t Event = Nothing;
		double Odds = 1.;
		EWhen When = EWhen::Any;
	};

	/** What the body is about otherwise, which the legs belong to. */
	enum EPosture : std::uint8_t { Standing = 1, Walking = 2, Seated = 4, Kneeling = 8, Leaning = 16, Squatting = 32, Perched = 64 };

	enum class EAct : std::uint8_t
	{
		None,
		// a rifle on a quiet watch
		GunChest, GunChestLow, GunStacked, GunDown, GunDownBelt, GunShoulder, GunCradle,
		// strolling and standing about
		Pockets, PocketOne, PocketJacket, BehindBack, Hips, HipOne, Crossed, HoldElbow, ReadPad, CallEar, SipCup, SipFlask, EatRoll, CarryBag, CarryToolbox, CarryCup, Tidy, Strap, Stretch,
		LookAround, ThumbsBelt, HandsFront, WristCheck, BagsTwo, BagFront, Wave,
		// before a shop front or a stall
		ShopLean, ShopThink, ShopPoint, ShopBag,
		// at a table
		TableDrink, TableFlask, TableBowl, TablePlate, TableRoll, TablePad, TableTalk, TableTalkCup, TableElbows, TableWait,
		// at a counter
		BarLean, BarDrink, BarWait, BarPoint, BarTalk,
		// behind one
		Wipe, PolishGlass, PourDrink, Serve, HandOver, Till, Stock, StaffLean,
		// serving at tables
		TrayTake, TrayCarry, TrayHigh, TraySet, TraySetBowl, TrayUnder, TrayBack, TrayAside, PlateTake, PlateCarry, PlateSet,
		// work at a panel, a machine, a wall
		PanelDriver, PanelWrench, PanelPress, PanelScan, PanelWeld, PanelLamp, PanelList, PanelWipe, PanelThink,
		// work on the floor, one knee down
		FloorWrench, FloorFit, FloorWeld, FloorScan, FloorPad, FloorBrush, FloorLamp, FloorBox,
		// about the place
		Sweep, CheckList, CountCrates, PadReport,
		// sitting with nothing in front of them
		BenchRest, BenchPad, BenchFlask, BenchLean, BenchBack, BenchRoll,
		// in talk, on their feet
		TalkHands, TalkOne, TalkPocket, TalkCrossed, TalkHip, TalkCup,
		// from one place to sweep to the next
		BroomCarry, BarMug, BarTea, TableTea, TableGlass,
		// a load: over into the other hand, and stood down for a moment
		ShiftBag, ShiftToolbox, RestBag, RestToolbox,
		// in the rain with nothing overhead
		RainCollar, RainArm, RainHug, RainPalm,
		// after a load, in the cold, and other small things
		DustHands, WipeBrow, RollShoulder, WarmHands, Yawn, ScratchHead, WatchSky, PointWay, TextPad, HandOnHeart, Pray,
		// trades (SpaceDailyActsMore.h)
		PanelGrind, PanelShield, PanelHeave, PanelPaint, PanelBuff, HoseCoil, Mop, TallyWalk, CookPan, Chop, PolishRow, ShelfSort,
		// idle, and not simply standing: at a rail, against a wall, on their heels, on an edge
		RailLean, RailElbow, WallFoot, WallArms, SquatHeels, SquatPad, BenchEdge, LedgeEdge, LedgeKnees, LedgeArms, LedgeRoll, LedgePad, StretchUp, StretchTwist, EatBox,
		// two together, about a point half way between them
		Clasp, ClaspBoth, GiveOut, GiveTake, ShowPad, LookPad, ArgueJab, ArguePalms, LaughBelly, LaughBack, KneelFriend,
		// about the player
		NodTo, NodHand, Pardon, BackOff, BackOffOne,
		// up from the table with what was in the hand
		HoldMug, HoldGlass, HoldTea,
		// before the goods: one of them taken up, looked at, shown to whoever sells it, and put back
		ShopPick,
		// at a table, with the cup they came with
		TableCoffee,
		Count
	};

	struct FAct
	{
		EAct Id = EAct::None;
		const char* Words = "";
		std::uint8_t Postures = Standing;
		EItem R = EItem::None, L = EItem::None;
		bool RestR = false, RestL = false; // they begin put down (on the table, the counter, the floor)
		bool Shuffle = false;              // the steps come in no order
		bool Mirrors = false;              // left-handed people do it the other way about
		const FStep* Steps = nullptr;
		int Count = 0;
		FVec PlaceR, PlaceL;               // where they stand when put down, from the middle of the job
		EItem Second = EItem::None;        // SwapR: the thing the right hand goes to
		FVec PlaceSecond;
		FVec Usual;                        // about where the job is, from between the feet; zero where any board or wall will do. For the tests
	};
	const FAct& ActOf(EAct Id); // SpaceDailyActs.h

	inline bool bLooksFirst = true; // at a thing, before they bend for it (off with -PriorLooksFirst)

	/** A hand that has to be somewhere while the clip runs: there from one second to another, on its way before and after. */
	struct FTouch { int Hand = 1; double From = 0., To = 0., In = .35, Out = .35; FHand At; EDo Do = EDo::Still; bool bLies = false, bRests = false; }; // (lies: there all along, and no reason to stay; rests: where this hand is whenever it is at nothing else)
	/** When something is taken, put down or passed over (EEvent). */
	struct FBeat { double At = 0.; std::uint16_t Event = 0; };
	/** An act by somebody who really did it (SpaceDailyTakes.h). */
	struct FTake
	{
		EAct Act = EAct::None;
		const char *Stand = nullptr, *Walk = nullptr, *StandLeft = nullptr, *WalkLeft = nullptr;
		bool bOnBody = false;    // the arms lie on the body on purpose
		bool bTells = false;     // only while they have the word
		bool bStick = false;     // both hands have one long thing, its head on the ground (the upper one is the right hand's, or the left's of the left-handed)
		bool bOnce = false;      // to its end and no further
		bool bWon = false;       // a film has shown it better than its plan: on by itself (off with -PriorRecorded)
		// Only the body under steps First to Last of the plan (a bag set down): the hand is there from Touch to Lets, its palm about at There (to its own side, ahead, above the soles).
		int First = -1, Last = -1; double Touch = 0., Lets = 0.; FVec There;
		double Face = 0., Bows = 0.; // where their head was turned to just then, to the hand's side and down (radians)
		const FTouch* Touches = nullptr; int NumTouches = 0;
		const FBeat* Beats = nullptr; int NumBeats = 0;
		const double* Leaves = nullptr; int NumLeaves = 0; // when they may break off; none: whenever no hand is at anything
		const double* Enters = nullptr; int NumEnters = 0; // where they are nearest to standing plainly: good moments to begin; none: anywhere
		double Length = 0.;      // these two are filled in by the game once the clips are there
		unsigned Has = 0;        // 1 standing, 2 walking, 4 and 8 the same left-handed
	};
	const FTake* ReachOf(EAct Id, int Step, std::uint32_t Which = 0); // the recorded body under this step of the plan (one of those there are), or null
	const FTake* TakeOf(EAct Id, int Which = 0); // the so-manieth of those whose clips are in the game, or null
	FTake* TakesToLoad(int& Count);
	/** Two who really spoke with one another: whoever listens and whoever tells, one after the other in the table. Begun together, once through. */
	FTake* PairTakes(int& Count);

	/** What is to be shown just now: each hand on its way from one place to the next. */
	struct FReach { FHand From, To; double T = 1.; };
	struct FShown
	{
		EAct Act = EAct::None;
		FReach Hand[2];         // left, right
		FBody Body;
		EItem Item[2] = {EItem::None, EItem::None}; // in the hand now
		EItem Placed[3] = {EItem::None, EItem::None, EItem::None}; // standing at its place now: the left's, the right's, the second
		double Weight = 0.;
		double Flow = 0.; // what runs out of a bottle, 0 to 1
		bool Mirrored = false;
		/** The captured clip the body goes by, how far it does, and where in it: that of the act before, until it has faded. */
		struct FClip { const FTake* Of = nullptr; double Share = 0., At = 0.; bool bLeft = false; } Clip;
		bool On() const { return Weight > .001; }
	};

	struct FNow
	{
		bool bStop = false;      // finish: put things down or away and let the arms go
		bool bHurry = false;     // drop it at once: an alarm
		bool bSpeaking = false, bListening = false;
		bool bWalking = false;
		bool bUpright = true; // on their feet, and leaning on nothing
		double Board = -1.; // how high above the soles the place of work is; -1: not known
	};

	inline FHand Mirror(FHand H)
	{
		H.At.X = -H.At.X; H.Finger.X = -H.Finger.X; H.Palm.X = -H.Palm.X; H.Pole.X = -H.Pole.X;
		return H;
	}

	/** One person's way through an act, with an order, a tempo and small differences of their own. */
	class FRoutine
	{
	public:
		const FShown& Now() const { return Shown; }
		EAct Act() const { return Shown.Act; }
		bool bOnFoot = false; // as of the last step of time: an act begins knowing it
		bool bUpright = true; // on their feet, and leaning on nothing
		bool Idle() const { return Shown.Act == EAct::None; }
		bool Stopping() const { return bEnding; }
		/** Everything is put away and the arms are on their way down: the moment to begin something else. */
		bool Leaving() const { return bGone; }
		/** The hands are where this step wants them. */
		bool Holds() const { return Reached; }
		int StepIndex() const { return Step; }
		/** What the hands are busy with, once they are there. */
		EDo Doing() const { return Reached && !bEnding ? Aim.Do : EDo::Still; }
		double Done() const { return Into; }
		/** A place other than the plan's for a thing put down, from the middle of the job. */
		FVec Place(int Which) const { return Places[Which]; }

		/** The thing already stands there. */
		void PutAt(int Which, const FVec& At) { Places[Which] = At; }

		/** No longer at this than it takes. */
		void Hasten() { Stay = std::min(Stay, std::max(Into-Travel, 0.)+Release()); }

		/** As they are for so much longer: somebody else is not there yet. */
		void Keep(double Much) { if (Reached && !bEnding) { Stay = std::max(Stay, Into-Travel+Much); } }

		/** What the right hand is to have changes hands now. */
		void Give(bool bHas) { Shown.Item[Shown.Mirrored ? 0 : 1] = bHas ? ActOf(Shown.Act).R : EItem::None; }

		/** Up from under the counter with it all, and set out there before anything else is done. */
		void FromBelow()
		{
			const FAct& Plan = ActOf(Shown.Act);
			if (!Plan.Steps) { return; }
			const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
			std::uint16_t Get = 0;
			Below = 0;
			if (Shown.Item[R] != EItem::None || Shown.Placed[R] != EItem::None) { Get |= GetR; Below |= Shown.Placed[R] != EItem::None ? PutR : 0; }
			if (Shown.Item[L] != EItem::None || Shown.Placed[L] != EItem::None) { Get |= GetL; Below |= Shown.Placed[L] != EItem::None ? PutL : 0; }
			if (!Get) { return; }
			for (int I = 0; I < 2; ++I) { Shown.Item[I] = Shown.Placed[I] = EItem::None; }
			FHand Down;
			Down.In = EFrame::Work; Down.At = {15.,-15.,-36.}; Down.Finger = {-.12,.52,-.85}; Down.Palm = {-.95,-.10,.05}; Down.Close = .5; Down.Pole = {.80,-.56,-.20};
			FStep First = {};
			First.Go = 1.05; First.Least = .35; First.Most = .8; First.Event = Get; First.DoLeft = !(Get&GetR);
			if (Get&GetR) { First.R = Down; }
			if (Get&GetL) { First.L = Mirror(Down); }
			First.Body.Lean = .24; First.Body.Nod = .30; First.Body.Stoop = .42; First.Body.Glance = Get&GetR ? .10 : -.10;
			Step = -1;
			From = Settling();
			Go(First, 1.);
		}

		/** InHand: they arrive with the things already in their hands. Fetch: what they hold comes out of a pocket and goes
		 * back into one. Side: the hand (0 left, 1 right) that has the thing now, or -1. */
		void Begin(EAct Id, std::uint32_t Seed, bool InHand = false, bool Fetch = false, int Side_ = -1)
		{
			const FAct& Plan = ActOf(Id);
			for (int I = 0; I < 2 && Shown.Act != EAct::None; ++I)
			{
				FReach& Hand = Shown.Hand[I];
				for (FHand* End : {&Hand.From, &Hand.To})
				{
					const bool bSecond = End->In == EFrame::Second;
					if (End->Held == EItem::None) { End->Held = bSecond ? ActOf(Shown.Act).Second : Through(I); }
					// (The new act has places of its own for its things: this hand sets out from where the old ones are.)
					if (bSecond || End->In == EFrame::Rest) { End->At = End->At+Places[bSecond ? 2 : I]; End->In = EFrame::Work; }
				}
			}
			const FReach Left = Shown.Hand[0], Right = Shown.Hand[1];
			const double Was = Shown.Weight;
			const FBody Body = Shown.Body;
			const bool bGoes = bOnFoot, bUp = bUpright;
			const FShown::FClip Clip = Shown.Clip; // (what is left of the last act's clip fades; it cannot be gone in one frame)
			*this = {};
			bOnFoot = bGoes; bUpright = bUp; Shown.Clip = Clip;
			if (!Plan.Steps || Plan.Count <= 0) { return; }
			Dice = Seed*2654435761u+0x9e3779b9u+static_cast<std::uint32_t>(Id)*7919u;
			if (!Dice) { Dice = 1; }
			for (int I = 0; I < 3; ++I) { Roll(); }
			Shown.Act = Id;
			Shown.Weight = Was;
			Tempo = Mix(.86, 1.18, Roll());
			Size = Mix(.94, 1.05, Roll());
			Shown.Mirrored = Plan.Mirrors && (Side_ < 0 ? Roll() < .28 : Side_ == 0);
			Take = TakeOf(Id);
			if (TakeOf(Id, 1))
			{
				// (Several people did it: each of ours has it from one of them.)
				int Count = 2;
				while (TakeOf(Id, Count)) { ++Count; }
				Take = TakeOf(Id, static_cast<int>(Roll()*(Count-.001)));
			}
			if (Take && Shown.Mirrored && !(Take->Has&12u)) { if (Side_ < 0) { Shown.Mirrored = false; } else { Take = nullptr; } }
			Drift = Roll()*300.;
			Shown.Hand[0] = Left; Shown.Hand[1] = Right;
			for (FReach& Hand : Shown.Hand) { if (Hand.T >= .999) { Hand.From = Hand.To; } }
			if (Was > .001) { Shown.Body = Body; }
			const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
			const auto Side = [this](FVec V) { if (Shown.Mirrored) { V.X = -V.X; } return V; };
			Places[L] = Side(Plan.PlaceL); Places[R] = Side(Plan.PlaceR); Places[2] = Side(Plan.PlaceSecond);
			for (FVec& P : Places) { P.X += 2.6*(Roll()-.5); P.Y += 2.2*(Roll()-.5); }
			const bool RestL = Plan.RestL && !InHand, RestR = Plan.RestR && !InHand;
			(RestL ? Shown.Placed : Shown.Item)[L] = Plan.L;
			(RestR ? Shown.Placed : Shown.Item)[R] = Plan.R;
			Shown.Placed[2] = Plan.Second;
			// (A thing that comes out of a pocket is not in the hand until it does.)
			for (int I = 0; I < Plan.Count; ++I)
			{
				if (Plan.Steps[I].Event&GetR && !InHand) { Shown.Item[R] = EItem::None; Shown.Placed[R] = EItem::None; }
				if (Plan.Steps[I].Event&GetL && !InHand) { Shown.Item[L] = EItem::None; Shown.Placed[L] = EItem::None; }
			}
			if (Fetch && !InHand)
			{
				if (Shown.Item[R] != EItem::None && !Plan.RestR) { Pocketed |= GetR; Shown.Item[R] = EItem::None; }
				if (Shown.Item[L] != EItem::None && !Plan.RestL) { Pocketed |= GetL; Shown.Item[L] = EItem::None; }
			}
			Step = -1;
			if (InHand && Plan.Steps[0].Event&(TakeR|GetR|TakeL|GetL)) { Step = 0; }
			else if (Plan.Shuffle) { Step = static_cast<int>(Roll()*(Plan.Count-.001)); --Step; }
			if (Pocketed)
			{
				FStep First = {};
				First.Go = .62; First.Least = .12; First.Most = .3; First.Event = Pocketed;
				if (Pocketed&GetR) { First.R = AtPocket(Plan.R); }
				if (Pocketed&GetL) { First.L = Mirror(AtPocket(Plan.L)); First.DoLeft = !(Pocketed&GetR); }
				First.Body.Nod = .16; First.Body.Glance = Pocketed&GetR ? .22 : -.22; First.Body.Lean = .02;
				StayDown(First.Body, Plan.Steps[0].Body);
				From = Settling();
				Go(First, 1.);
				return;
			}
			FNow Now;
			Now.bWalking = bOnFoot; Now.bUpright = bUpright;
			Next(Now);
		}

		/** From here on by this one clip, from its beginning, whatever the act's own are. */
		void Follow(const FTake* Of)
		{
			if (!Of || Idle()) { return; }
			Take = Of; Shown.Mirrored = false;
			Enter();
			Start = 0.; Rate = 1.;
		}
		bool Follows(const FTake* Of) const { return bTaking && Take == Of; }

		/** Nobody saw them begin: they are at it already. */
		void Settled()
		{
			if (Idle()) { return; }
			Shown.Weight = 1.;
			Into = Travel;
			if (bTaking) { Shown.Clip = {Take, 1., Start, Shown.Mirrored}; Shown.Body = {}; for (int I = 0; I < 2; ++I) { Shown.Hand[I].From = Shown.Hand[I].To = Idles(I); Shown.Hand[I].T = 1.; } return; }
			Shown.Hand[0] = {Goal[0], Goal[0], 1.}; Shown.Hand[1] = {Goal[1], Goal[1], 1.};
			From = Shown.Body = Aim.Body;
		}

		void Advance(double Dt, const FNow& Now)
		{
			Dt = std::clamp(Dt, 0., .1);
			bOnFoot = Now.bWalking; bUpright = Now.bUpright;
			if (!bTaking || Now.bHurry) { FadeClip(Dt, Now.bHurry); }
			if (Idle())
			{
				Shown.Weight = std::max(0., Shown.Weight-Dt/.45);
				return;
			}
			if (Now.bHurry)
			{
				// (A rifle has weight: brought up from beside the leg in five frames it looked like a toy.)
				Shown.Weight = std::max(0., Shown.Weight-Dt/(Shown.Item[0] == EItem::Gun || Shown.Item[1] == EItem::Gun ? .46 : .30));
				if (Shown.Weight <= 0.) { Clear(); }
				return;
			}
			if (bTaking) { AdvanceTake(Dt, Now); return; }
			const FAct& Plan = ActOf(Shown.Act);
			Into += Dt*Tempo;
			Drift += Dt;
			Shown.Weight = std::min(1., Shown.Weight+Dt/.5);
			if (Now.bStop && !bEnding) { bEnding = true; Stay = std::min(Stay, Into > Travel ? Into-Travel+Release() : .15); }
			// (They have stopped, or set off: what belongs to the other is not held to its end.)
			if (!bEnding && !bGone && (Aim.When == EWhen::OnFoot || Aim.When == EWhen::Stood) && !Fits(Aim, Now)) { Stay = std::min(Stay, Into > Travel ? Into-Travel+Release() : .15); Aim.When = EWhen::Any; }
			// (The first step was chosen before anybody said how high the place is, or the last act's clip was still going: the hands wait for that, for half a second at most.)
			if (bAsks) { Reach(Now); if (bAsks) { Into = 0.; } }
			if (!Reached && Into >= Travel) { Reached = true; Happen(Aim.Event); }
			if (Into >= Travel+Stay)
			{
				if (bGone) { Clear(); return; }
				Next(Now);
			}
			const double T = Into/std::max(Travel, .01);
			// The hand that does the work goes first, the other follows a moment behind; the eyes go before either.
			const int Lead = Aim.DoLeft != Shown.Mirrored ? 0 : 1;
			Shown.Hand[Lead].T = Ease(T*1.08);
			Shown.Hand[1-Lead].T = Ease(T*1.10-.10);
			Shown.Body = Mix(From, Aim.Body, Ease(T));
			const double Eyes = Ease(T*1.4);
			Shown.Body.Nod = Mix(From.Nod, Aim.Body.Nod, Eyes);
			Shown.Body.Glance = Mix(From.Glance, Aim.Body.Glance, Eyes);
			const double Held = Into-Travel;
			const double Busy = Held > 0. ? Ease(Held/.35)*Ease((Stay-Held)/std::min(.32, Release())) : 0.;
			Shown.Hand[0].To = Goal[0]; Shown.Hand[1].To = Goal[1];
			Shown.Flow = 0.;
			Move(Aim.Do, std::max(Held, 0.), Busy, Shown.Hand[Lead].To, Shown.Hand[1-Lead].To, Lead ? 1. : -1.);
			AddSway(Shown.Body, 1.);
			if (Shown.Clip.Of && Shown.Clip.Of->First >= 0) { Shown.Body = Mix(Shown.Body, FBody{}, Ease(Shown.Clip.Share)); LookFirst(); }
		}

	private:
		/** They look at the thing before they bend for it, and then the back brings the head down. (Whoever was filmed at it knew where it stood, and looked up and away.) */
		void LookFirst()
		{
			const FTake& T = *Shown.Clip.Of; const double At = Shown.Clip.At;
			if (!bLooksFirst) { return; }
			const double Out = std::hypot(T.There.X, T.There.Y);
			if (T.Touch < 1.2)
			{
				// (At a table the head went the other way as the arm went out. Here it stays with the hand till that has it.)
				const double Most = .7*Ease(At/.5)*(1.-Ease((At-T.Lets-.05)/.55));
				Shown.Body.Nod += Most*(std::atan2(150.-T.There.Z, Out)-T.Bows); Shown.Body.Glance += (Shown.Clip.bLeft ? -1. : 1.)*Most*(std::atan2(T.There.X, T.There.Y)-T.Face);
				return;
			}
			if (Under != Shown.Clip.Of || bGone) { return; }
			const double Much = .62*Ease(At/.45)*(1.-Ease((At-T.Touch+.95)/.7));
			Shown.Body.Nod += Much*std::atan2(150.-T.There.Z, Out); Shown.Body.Glance += (Shown.Clip.bLeft ? -1. : 1.)*Much*std::atan2(T.There.X, T.There.Y);
		}
		static double Wrapped(double At, const FTake* Of) { const double Lasts = Of ? Of->Length : 0.; return Lasts > .1 ? At-Lasts*std::floor(At/Lasts) : At; }
		/** The body goes back to how they stand, and the clip runs on under it for as long as that takes. */
		void FadeClip(double Dt, bool bQuick = false)
		{
			auto& Clip = Shown.Clip;
			if (Clip.Of && Clip.Of->First >= 0 && !bOnFoot && bUpright && !bTaking && !bQuick) { RunReach(Dt); return; }
			if (Clip.Share <= 0.) { return; }
			Clip.Share -= Dt/.5; Clip.At = Wrapped(Clip.At+Dt, Clip.Of);
			if (Clip.Share <= 0.) { Clip = {}; }
		}
		/** Down to the place as the hand comes there, slowly on while it is at it, and up again whatever the plan does next: it ends as they stand. */
		void RunReach(double Dt)
		{
			auto& Clip = Shown.Clip; const FTake& T = *Clip.Of;
			if (Under == Clip.Of && Step >= T.First && Step <= T.Last && !bGone)
			{
				Clip.Share = std::min(1., Clip.Share+Dt/.3);
				const double Left = (Travel-Into)/Tempo;
				if (Clip.At < T.Touch) { Clip.At = std::min(T.Touch, Clip.At+Dt*std::clamp((T.Touch-Clip.At)/std::max(Left, Dt), .5, 1.5)); return; }
				Clip.At = std::min(T.Lets, Clip.At+Dt*std::clamp((T.Lets-Clip.At)/std::max(Left+Stay/Tempo, Dt), 0., 1.));
				return;
			}
			Under = nullptr;
			Clip.At = std::min(T.Length, Clip.At+Dt);
			if (Clip.At > T.Length-.45) { Clip.Share -= Dt/.45; }
			else { Clip.Share = std::min(1., Clip.Share+Dt/.3); }
			if (Clip.Share <= 0.) { Clip = {}; }
		}
		/** A step somebody was filmed at: the body goes by them if the place is about where theirs was. One at a time. */
		void Reach(const FNow& Now)
		{
			const FTake* T = Under && Under->Act == Shown.Act && Step >= Under->First && Step <= Under->Last ? Under : ReachOf(Shown.Act, Step, Dice>>9);
			const bool bFirst = bBegins; bBegins = false; bAsks = false;
			if (!T) { return; }
			const bool bLeft = Shown.Mirrored != Aim.DoLeft; const int Hand = bLeft ? 0 : 1;
			auto& Clip = Shown.Clip;
			if (Now.bWalking || !Now.bUpright || !(T->Has&(bLeft ? 4u : 1u)) || (Clip.Share > 0. && (Clip.Of != T || Under != T)))
			{
				bBegins = bFirst && Clip.Share > 0. && Clip.Of && Clip.Of->First < 0 && !Now.bWalking && Now.bUpright; bAsks = bBegins; return;
			}
			if (Under != T)
			{
				// (The plan's place, of the last step where there are several: before that the hand only hovers.)
				const FHand& End = T->Last > Step ? (Aim.DoLeft ? ActOf(Shown.Act).Steps[T->Last].L : ActOf(Shown.Act).Steps[T->Last].R) : Goal[Hand];
				if (Now.Board < 0.) { bAsks = bFirst && Into <= 0.; return; }
				if (End.In == EFrame::Work || End.In == EFrame::Rest)
				{
					const FGrip& Grip = GripOf(Shown.Item[Hand] != EItem::None ? Shown.Item[Hand] : Shown.Placed[Hand]);
					const double High = Now.Board+End.At.Z+(End.In == EFrame::Rest ? Places[Hand].Z : 0.)+(End.Point == EPoint::Item ? -Grip.Z.Dot(Grip.At) : 0.); // (it stands upright there)
					if (std::abs(High-T->There.Z) > 12.) { return; }
				}
			}
			if (Under != T) { Under = T; Clip = {T, 0., 0., bLeft}; }
			Travel = std::max(Travel, Into+(T->Touch-Clip.At)*.95*Tempo);
			if (Step < T->Last) { Stay *= .5; }
			// (The other hand does as theirs did, unless it has something to do or to hold.)
			FHand& Other = Goal[1-Hand];
			if (!(Aim.Event&(Hand ? TakeL|PutL|GetL|StowL : TakeR|PutR|GetR|StowR)) && Shown.Item[1-Hand] == EItem::None) { Other = FHand{}; }
		}
		void Clear() { const FShown::FClip Clip = Shown.Clip; const bool bUp = bUpright, bGoes = bOnFoot; *this = {}; Shown.Clip = Clip; bUpright = bUp; bOnFoot = bGoes; }
		/** A hand the clip has, closed round whatever is in it. */
		FHand Free(int Side) const { FHand H; if (Shown.Item[Side] != EItem::None) { H.Close = GripOf(Shown.Item[Side]).Close; H.Held = Shown.Item[Side]; } return H; }
		/** Where a hand of theirs is while the clip has it at nothing: where theirs was, or where ours belongs if they had something else in it. */
		FHand Idles(int Side) const
		{
			for (int I = 0; Take && !bOnFoot && I < Take->NumTouches; ++I) { const FTouch& T = Take->Touches[I]; if (T.bRests && (Shown.Mirrored ? 1-T.Hand : T.Hand) == Side) { return Shown.Mirrored ? Mirror(T.At) : T.At; } }
			return Free(Side);
		}

		/** Whether the clip can begin now: there is one for how they stand or go, and they have in the hand what it begins with. */
		bool CanTake(const FNow& Now) const
		{
			if (!Take || bDone || !Now.bUpright || (Take->bTells && !Now.bSpeaking) || !(Take->Has&((Now.bWalking ? 2u : 1u)<<(Shown.Mirrored ? 2 : 0)))) { return false; }
			const FAct& Plan = ActOf(Shown.Act);
			const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
			std::uint16_t First[2] = {0, 0}; // left, right
			for (int I = 0; I < Take->NumBeats && !Now.bWalking; ++I)
			{
				const std::uint16_t E = Take->Beats[I].Event;
				if (!First[1]) { First[1] = E&(TakeR|GetR|PutR|StowR); }
				if (!First[0]) { First[0] = E&(TakeL|GetL|PutL|StowL); }
			}
			if (Plan.R != EItem::None && (Shown.Item[R] == EItem::None) != ((First[1]&(TakeR|GetR)) != 0)) { return false; }
			if (Plan.L != EItem::None && (Shown.Item[L] == EItem::None) != ((First[0]&(TakeL|GetL)) != 0)) { return false; }
			return true;
		}

		void Enter()
		{
			bTaking = Reached = true;
			Aim = FStep{};
			Into = 0.; Travel = .6; Stay = 1.e6;
			for (int I = 0; I < 2; ++I) { Shown.Hand[I].To = Goal[I] = Idles(I); Shown.Hand[I].T = 0.; Way[I] = 0.; }
			// (Where nothing has to happen in order, nobody begins at the beginning: two neighbours would be in step.)
			Start = Take->NumBeats > 0 || Take->bOnce ? 0. : Take->NumEnters > 0 ? Take->Enters[static_cast<int>(Roll()*(Take->NumEnters-.001))] : Roll()*Take->Length;
			StopFor = 0.;
			Rate = Mix(.94, 1.06, Roll());
			Shown.Flow = 0.;
		}

		/** The clip runs; what is done with the hands comes from where it is. */
		void AdvanceTake(double Dt, const FNow& Now)
		{
			Into += Dt; Drift += Dt;
			Shown.Weight = std::min(1., Shown.Weight+Dt/.5);
			auto& Clip = Shown.Clip;
			if (Now.bStop) { bEnding = true; StopFor += Dt; }
			if (Clip.Of != Take || Clip.bLeft != Shown.Mirrored)
			{
				// (The one before has to go first: one clip at a time.)
				// (Out of a reach they come up as they went down: folded to the ground, the back was straight again in a third of a second.)
				if (Clip.Share > 0. && Clip.Of && Clip.Of->First >= 0 && !Now.bWalking && Now.bUpright) { Under = nullptr; RunReach(Dt); }
				else if (Clip.Share > 0.) { FadeClip(Dt*1.6); if (Take->bOnce && Take->NumBeats <= 0) { Start += Dt; } } // (two who began together stay together)
				if (Clip.Share <= 0.) { Clip = {Take, 0., Start, Shown.Mirrored}; Into = 0.; }
				else { Into = std::min(Into, Travel); }
			}
			const bool bMine = Clip.Of == Take && Clip.bLeft == Shown.Mirrored;
			const double Was = Clip.At;
			if (bMine) { Clip.Share = std::min(1., Clip.Share+Dt/.5); Clip.At = Wrapped(Was+Dt*Rate, Take); }
			const bool bRound = Clip.At < Was;
			const auto Passed = [&](double At) { return bMine && (bRound ? At > Was || At <= Clip.At : At > Was && At <= Clip.At); };
			if (!Now.bWalking) { for (int I = 0; I < Take->NumBeats; ++I) { if (Passed(Take->Beats[I].At)) { Happen(Take->Beats[I].Event); } } }
			const double Begun = Ease(Into/Travel);
			Shown.Body = Mix(From, FBody{}, Begun);
			AddSway(Shown.Body, 1.-Clip.Share);
			bool bBusy = false;
			for (int Side = 0; Side < 2; ++Side)
			{
				FReach& Hand = Shown.Hand[Side];
				if (Begun < 1.) { Hand.To = Goal[Side] = Idles(Side); Hand.T = Begun; continue; }
				// The strongest touch of this hand just now; on foot there is none.
				double Much = 0.;
				const FTouch* Best = nullptr;
				for (int I = 0; I < Take->NumTouches && !Now.bWalking && bMine; ++I)
				{
					const FTouch& T = Take->Touches[I];
					if (T.bRests || (Clip.bLeft ? 1-T.Hand : T.Hand) != Side) { continue; }
					// (One that reaches over the end of the loop goes on at its beginning.)
					const double At = Clip.At < T.From-T.In-.01 ? Clip.At+Take->Length : Clip.At;
					const double W = Ease((At-(T.From-T.In))/std::max(T.In, .05))*Ease((T.To+T.Out-At)/std::max(T.Out, .05));
					if (W > Much) { Much = W; Best = &T; }
				}
				Hand.From = Idles(Side);
				if (Best) { Hand.To = Clip.bLeft ? Mirror(Best->At) : Best->At; }
				else if (Way[Side] <= 0.) { Hand.To = Hand.From; }
				// (A clip that jumps to its other place, or a walk that begins, lets go of nothing in one frame.)
				const double Quick = Dt/(Best && Best->bLies ? .35 : .2);
				Way[Side] = Much > Way[Side] ? std::min(Much, Way[Side]+Quick) : std::max(Much, Way[Side]-Quick);
				Hand.T = Way[Side];
				Goal[Side] = Hand.To;
				if (Best && Best->Do != EDo::Still && Way[Side] > .5)
				{
					// (What the hand does there is the plan's; the trunk and the head do as they did.)
					const FBody Body = Shown.Body; const double Was_ = Stay;
					Stay = Best->To-Best->From;
					const double At = Clip.At < Best->From-Best->In-.01 ? Clip.At+Take->Length : Clip.At;
					FHand Other;
					Move(Best->Do, std::clamp(At-Best->From, 0., Stay), Ease((Way[Side]-.5)/.5), Hand.To, Other, Side ? 1. : -1.);
					Shown.Body = Body; Stay = Was_;
				}
				bBusy |= Way[Side] > .02 && !(Best && Best->bLies);
			}
			if (Take->bOnce && bMine && Clip.At > Take->Length-.5) { bDone = bEnding = true; }
			if (Begun < 1. || bBusy) { return; }
			bool bMay = bDone || Take->NumLeaves <= 0 || Now.bWalking || StopFor > 5.;
			for (int I = 0; I < Take->NumLeaves; ++I) { bMay |= Passed(Take->Leaves[I]); }
			const bool bFits = Now.bUpright && (Take->Has&((Now.bWalking ? 2u : 1u)<<(Shown.Mirrored ? 2 : 0))) != 0 && (!Take->bTells || Now.bSpeaking);
			if ((bEnding && bMay) || !bFits) { Leave(Now); }
		}

		/** On by the plan: to the end of the act, which puts things where they belong, or with it where there is no clip for this. */
		void Leave(const FNow& Now)
		{
			bTaking = false;
			// (From where it lies, if it does.)
			for (int I = 0; I < 2; ++I) { const FHand At = Way[I] > .5 ? Goal[I] : Idles(I); Shown.Hand[I].From = Shown.Hand[I].To = Goal[I] = At; Shown.Hand[I].T = 1.; }
			Next(Now);
		}

		/** Nobody is ever quite still. */
		void AddSway(FBody& B, double Much) const
		{
			B.Side += Much*(.12*std::sin(Drift*.63)+.07*std::sin(Drift*1.31+1.1));
			B.Lean += Much*.008*std::sin(Drift*.53+.4);
			B.Turn += Much*.012*std::sin(Drift*.37+2.);
			B.Glance += Much*.03*std::sin(Drift*.29+.7);
		}

		/** Where the trunk sets out from, without the sway that is added every frame: counted twice, everybody twitched at each new step. */
		FBody Settling() const { FBody B = Shown.Body; AddSway(B, -1.); return B; }

		/** On their heels, or on the edge of something: nobody gets up for what is in a pocket. */
		static void StayDown(FBody& B, const FBody& As) { if (As.Stoop > .9) { B.Stoop = As.Stoop; B.Lean = As.Lean+.04; } B.Foot = As.Foot; }

		/** At the hip, where a pad or a tool is kept. */
		static FHand AtPocket(EItem What = EItem::None)
		{
			FHand H;
			H.In = EFrame::Hip; H.At = {15.,2.,2.}; H.Finger = {-.20,.10,-.97}; H.Palm = {-1.,0.,0.}; H.Close = .5; H.Pole = {.45,-.88,0.};
			// (A reader is too big for a pocket: it hangs on the belt beside the hip, and the hand comes to it from in front.)
			if (What == EItem::Scanner) { H.At = {19.5,4.,2.}; H.Palm = {-.68,-.73,0.}; }
			return H;
		}

		/** What that hand has, or is after, in the act that is on. */
		EItem Through(int Side) const
		{
			if (Shown.Item[Side] != EItem::None) { return Shown.Item[Side]; }
			const FAct& Plan = ActOf(Shown.Act);
			return (Side == 1) != Shown.Mirrored ? Plan.R : Plan.L;
		}

		/** What they carry about with them and take away again, whether or not anybody saw it come out. */
		bool Own(int Side, EItem Item) const
		{
			const FAct& Plan = ActOf(Shown.Act);
			const bool bRight = (Side == 1) != Shown.Mirrored;
			return (Item == EItem::Pad || Item == EItem::Flask) && !(bRight ? Plan.RestR : Plan.RestL);
		}

		void Happen(std::uint16_t Event)
		{
			const FAct& Plan = ActOf(Shown.Act);
			const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
			if (Event&(TakeR|GetR)) { Shown.Item[R] = Plan.R; Shown.Placed[R] = EItem::None; }
			if (Event&(TakeL|GetL)) { Shown.Item[L] = Plan.L; Shown.Placed[L] = EItem::None; }
			if (Event&PutR) { Shown.Placed[R] = Plan.R; Shown.Item[R] = EItem::None; }
			if (Event&PutL) { Shown.Placed[L] = Plan.L; Shown.Item[L] = EItem::None; }
			if (Event&StowR) { Shown.Item[R] = EItem::None; }
			if (Event&StowL) { Shown.Item[L] = EItem::None; }
			if (Event&Pass)
			{
				for (int I = 0; I < 2; ++I) { if (Goal[I].Held == EItem::None) { Goal[I].Held = Through(I); } }
				Shown.Item[L] = Shown.Item[R]; Shown.Item[R] = EItem::None;
				Shown.Mirrored = !Shown.Mirrored;
			}
			if (Event&SwapR)
			{
				if (Shown.Item[R] == Plan.Second) { Shown.Item[R] = EItem::None; Shown.Placed[2] = Plan.Second; }
				else { Shown.Item[R] = Plan.Second; Shown.Placed[2] = EItem::None; }
			}
		}

		bool Fits(const FStep& S, const FNow& Now) const
		{
			if (S.When == EWhen::Speaking) { return Now.bSpeaking; }
			if (S.When == EWhen::Listening) { return !Now.bSpeaking; }
			if (S.When == EWhen::OnFoot) { return Now.bWalking; }
			if (S.When == EWhen::Stood) { return !Now.bWalking; }
			return true;
		}

		void Next(const FNow& Now)
		{
			const FAct& Plan = ActOf(Shown.Act);
			From = Settling();
			for (int I = 0; I < 2; ++I) { FReach& Hand = Shown.Hand[I]; if (Hand.T >= .999) { Hand.From = Hand.To; if (Hand.From.Held == EItem::None) { Hand.From.Held = Through(I); } } }
			if (bEnding || Below) { Under = nullptr; }
			if (bEnding)
			{
				// Whatever is in their hands goes back where it came from first.
				if (!bPutBack)
				{
					// (Their own, out of a pocket, and lying on the table: it is taken up first.)
					if (!bTookUp)
					{
						bTookUp = true;
						const int Rt = Shown.Mirrored ? 0 : 1;
						const bool bLies = Shown.Placed[Rt] != EItem::None && Own(Rt, Shown.Placed[Rt]);
						for (int I = 0; bLies && I < Plan.Count; ++I)
						{
							if (!(Plan.Steps[I].Event&PutR)) { continue; }
							FStep Up = Plan.Steps[I];
							Up.Do = EDo::Still; Up.Event = TakeR; Up.Go = .7; Up.Least = Up.Most = .1;
							Go(Up, .92);
							return;
						}
					}
					bPutBack = true;
					const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
					FStep Back = Aim;
					Back.Do = EDo::Still; Back.Event = Nothing; Back.Go = .7; Back.Least = Back.Most = .12;
					Back.Body = {}; Back.Body.Lean = .06; Back.Body.Nod = .10;
					bool bAny = false;
					const bool OwnR = Own(R, Shown.Item[R]), OwnL = Own(L, Shown.Item[L]);
					for (int I = 0; I < Plan.Count; ++I)
					{
						const FStep& S = Plan.Steps[I];
						if (!OwnR && S.Event&(PutR|StowR) && Shown.Item[R] != EItem::None) { Back.R = S.R; Back.Event |= S.Event&(PutR|StowR); Back.Body = S.Body; bAny = true; }
						if (!OwnL && S.Event&(PutL|StowL) && Shown.Item[L] != EItem::None) { Back.L = S.L; Back.Event |= S.Event&(PutL|StowL); bAny = true; }
					}
					if ((OwnR || Pocketed&GetR) && Shown.Item[R] != EItem::None && !(Back.Event&(PutR|StowR))) { Back.R = AtPocket(Shown.Item[R]); Back.Event |= StowR; bAny = true; }
					if ((OwnL || Pocketed&GetL) && Shown.Item[L] != EItem::None && !(Back.Event&(PutL|StowL))) { Back.L = Mirror(AtPocket(Shown.Item[L])); Back.Event |= StowL; bAny = true; }
					// (The other hand lets go of a long handle first, or it is dragged through the belly after it.)
					if (Back.R.In == EFrame::Hip && Back.L.In == EFrame::Other) { Back.L = {}; }
					if (Back.L.In == EFrame::Hip && Back.R.In == EFrame::Other) { Back.R = {}; }
					if (Aim.Body.Stoop > .9) { StayDown(Back.Body, Aim.Body); }
					if (bAny) { Go(Back, .92); return; }
				}
				FStep Away = {};
				Away.Go = .8; Away.Least = Away.Most = .02;
				bGone = true;
				Go(Away, 1.);
				return;
			}
			if (Below && !bEnding)
			{
				FStep Set = {};
				Set.Go = 1.; Set.Least = .2; Set.Most = .4; Set.Event = Below; Set.DoLeft = !(Below&PutR);
				FHand On;
				On.In = EFrame::Rest; On.Finger = {-.87,-.50,0.}; On.Palm = {0.,0.,1.}; On.Close = .5; On.Point = EPoint::Item;
				if (Below&PutR) { Set.R = On; }
				if (Below&PutL) { Set.L = Mirror(On); }
				Set.Body.Lean = .13; Set.Body.Nod = .16; Set.Body.Stoop = .03;
				Below = 0;
				Go(Set, 1.);
				return;
			}
			if (CanTake(Now)) { Enter(); return; }
			int Pick = Step;
			for (int Try = 0; Try < 60; ++Try) // (after fourteen it took what did not fit)
			{
				if (Plan.Shuffle)
				{
					Pick = static_cast<int>(Roll()*(Plan.Count-.001));
					if (Plan.Count > 2 && (Pick == Step || (Pick == Before && Try < 6))) { continue; }
				}
				else { Pick = (Pick+1)%Plan.Count; }
				const FStep& S = Plan.Steps[Pick];
				if (Fits(S, Now) && Roll() < S.Odds && Able(S)) { break; }
			}
			Before = Step; Step = Pick;
			Go(Plan.Steps[Step], 1.);
			Reach(Now);
		}

		/** Nobody takes up what they hold already, or puts down what they do not. */
		bool Able(const FStep& S) const
		{
			const int L = Shown.Mirrored ? 1 : 0, R = 1-L;
			if (S.Event&(TakeR|GetR) && Shown.Item[R] != EItem::None) { return false; }
			if (S.Event&(TakeL|GetL) && Shown.Item[L] != EItem::None) { return false; }
			if (S.Event&(PutR|StowR) && Shown.Item[R] == EItem::None) { return false; }
			if (S.Event&(PutL|StowL) && Shown.Item[L] == EItem::None) { return false; }
			return true;
		}

		void Go(const FStep& S, double Quick)
		{
			Aim = S;
			if (Shown.Mirrored)
			{
				Goal[0] = Mirror(S.R); Goal[1] = Mirror(S.L);
				Aim.Body.Turn = -Aim.Body.Turn; Aim.Body.Side = -Aim.Body.Side; Aim.Body.Glance = -Aim.Body.Glance; Aim.Body.Tilt = -Aim.Body.Tilt;
			}
			else { Goal[0] = S.L; Goal[1] = S.R; }
			// The same thing is never done in quite the same place twice.
			for (FHand& Hand : Goal)
			{
				if (Hand.In == EFrame::Work && Hand.Point == EPoint::Palm) { Hand.At.X += 3.4*(Roll()-.5); Hand.At.Y += 2.4*(Roll()-.5); }
				else if (Hand.In == EFrame::Work) { Hand.At.X += 2.*(Roll()-.5); Hand.At.Z += 1.2*(Roll()-.5); }
				else if (Hand.In == EFrame::Chest) { Hand.At = Hand.At*Size; Hand.At.X += 1.6*(Roll()-.5); Hand.At.Z += 2.2*(Roll()-.5); }
			}
			Aim.Body.Glance += .10*(Roll()-.5); Aim.Body.Turn += .03*(Roll()-.5); Aim.Body.Lean += .02*(Roll()-.5);
			Shown.Hand[0].T = Shown.Hand[1].T = 0.;
			// (A long way takes longer, and round the body longer still: no hand is flung there.)
			double Way = 0.;
			for (int I = 0; I < 2; ++I) { Way = std::max(Way, Far(I)); }
			Travel = std::max(std::max(S.Go, .05)*Mix(.92, 1.14, Roll())*Quick, std::min(Way/Hurry, 1.7)*Tempo);
			Stay = Mix(S.Least, S.Most, Roll());
			Into = 0.;
			Reached = false;
		}

		/** Roughly where a hand is, on somebody of the usual build: enough to tell a long way from a short one. */
		FVec Roughly(const FHand& H, int Side) const
		{
			switch (H.In)
			{
			case EFrame::Chest: return FVec{0.,0.,134.}+H.At;
			case EFrame::Mouth: return FVec{0.,12.,157.}+H.At;
			case EFrame::Hip: return FVec{0.,0.,97.}+(H.Point == EPoint::Item && H.At.Z < -30. ? FVec{H.At.X,H.At.Y,-14.} : H.At);
			case EFrame::Work: return FVec{0.,44.,104.}+H.At;
			case EFrame::Rest: return FVec{0.,44.,110.}+Places[Side]+H.At;
			case EFrame::Second: return FVec{0.,44.,110.}+Places[2]+H.At;
			case EFrame::Other: return {Side ? 10. : -10., 34., 118.};
			default: return {Side ? 25. : -25., 2., 82.};
			}
		}

		/** The least it takes to leave off what they are at: a bottle is stood up again first. */
		double Release() const { return Aim.Do == EDo::Pour && Reached ? .8 : .34; }

		double Far(int Side) const
		{
			const FVec A = Roughly(Shown.Hand[Side].From, Side), B = Roughly(Goal[Side], Side);
			const bool bRound = (A.Y < -4. && B.Y > 8.) || (B.Y < -4. && A.Y > 8.);
			// (The trunk takes the shoulders along: that is part of the way too.)
			const double Trunk = 58.*std::abs(Aim.Body.Lean-Shown.Body.Lean)+42.*std::abs(Aim.Body.Stoop-Shown.Body.Stoop)+20.*std::abs(Aim.Body.Turn-Shown.Body.Turn);
			// (Out from behind and across to the other side is the longest of all.)
			const bool bAcross = bRound && std::max(A.X*(Side ? -1. : 1.), B.X*(Side ? -1. : 1.)) > -4.;
			// (So does turning the hand right over.)
			const FHand& Now = Shown.Hand[Side].From;
			const double Over = std::acos(std::clamp(Now.Finger.Unit().Dot(Goal[Side].Finger.Unit()), -1., 1.))+std::acos(std::clamp(Now.Palm.Unit().Dot(Goal[Side].Palm.Unit()), -1., 1.));
			return (B-A).Size()+Trunk+(bAcross ? 100. : bRound ? 55. : 0.)+13.*std::max(0., Over-2.2);
		}

		static void Swing(FHand& H, const FVec& Axis, double Angle)
		{
			const auto About = [&](const FVec& V) { return V*std::cos(Angle)+Axis.Cross(V)*std::sin(Angle)+Axis*(Axis.Dot(V)*(1.-std::cos(Angle))); };
			H.Finger = About(H.Finger); H.Palm = About(H.Palm);
		}

		void Move(EDo Do, double T, double Much, FHand& H, FHand& O, double Hand)
		{
			if (Much <= 0.) { return; }
			FBody& B = Shown.Body;
			const double Pi = 3.141592653589793;
			const auto Bell = [](double X, double Middle, double Width) { const double D = (X-Middle)/Width; return std::exp(-D*D); };
			switch (Do)
			{
			case EDo::Sip:
			{
				// The vessel tips as the head goes back a little, then a swallow.
				const double Tip = Ease(T/.55)*Ease((Stay-T)/.45);
				Swing(H, {1.,0.,0.}, .62*Tip);
				B.Nod -= .16*Tip-.05*Bell(T, Stay*.72, .12);
				break;
			}
			case EDo::Bite:
			{
				const double In = Bell(T, .22, .16);
				H.At.Y -= .8*In; B.Nod += .06*In;
				break;
			}
			case EDo::Stir:
				H.At.X += Much*2.2*std::sin(T*5.2); H.At.Y += Much*1.7*std::cos(T*4.3+.4); H.At.Z += Much*1.4*std::max(0., std::sin(T*2.2));
				break;
			case EDo::Wipe:
			{
				// Long strokes with a turn at each end, moving along the board.
				const double Way = T*2.7, Along = std::sin(T*.55+Drift*.1);
				H.At.X += Much*(11.*std::sin(Way)+9.*Along); H.At.Y += Much*(4.5*std::sin(Way*.5)+2.*std::cos(Way));
				B.Turn += Much*Hand*(.05*std::sin(Way)+.05*Along); B.Lean += Much*.02*std::cos(Way);
				break;
			}
			case EDo::Polish:
				Swing(H, {0.,0.,1.}, Much*.55*std::sin(T*4.6)); H.At.Z += Much*1.8*std::sin(T*1.7); Swing(O, {0.,0.,1.}, -Much*.24*std::sin(T*4.6));
				break;
			case EDo::Pour:
			{
				// The bottle turns about its own lip, which comes to stand over the glass first. Nothing runs until the lip is past level.
				const double Tip = Ease(T/.95)*Ease((Stay-T)/.75), Over = Ease(T/.6)*Ease((Stay-T)/.5);
				const FVec Before = H.Palm.Unit(), Lip = H.At+Before*Long;
				const FVec Up = Mix(Before, {-Hand*.97,.14,-.24}, Tip).Unit();
				const FVec Glass = Places[Hand > 0. ? 0 : 1]+FVec{Hand*1.6,1.5,22.5};
				H.At = Mix(Lip, Glass, Over)-Up*Long;
				H.Finger = Mix(H.Finger, {-Hand*.20,-.42,-.88}, Tip);
				H.Palm = Up;
				Shown.Flow = Ease((-.02-Up.Z)/.12)*Ease((Over-.9)/.1);
				B.Nod += .06*Tip;
				break;
			}
			case EDo::Type: case EDo::Press: case EDo::Tap: case EDo::Drum:
			{
				const double Rate = Do == EDo::Type ? 3.1 : Do == EDo::Drum ? 5.5 : 1.35;
				const double At = T*Rate, Part = At-std::floor(At), Dice2 = std::sin(std::floor(At)*12.9898+Drift*.01)*43758.5453, Skip = Dice2-std::floor(Dice2);
				const double Dip = (Do == EDo::Type ? Skip > .3 : Do == EDo::Drum ? std::fmod(T, 2.6) < 1. : Skip > .2) ? std::sin(Pi*std::clamp(Part/.55, 0., 1.)) : 0.;
				const double Deep = Do == EDo::Press ? 2.2 : Do == EDo::Drum ? .6 : 1.4;
				H.At = H.At+H.Palm*(Much*Deep*Dip*Dip);
				if (Do != EDo::Drum)
				{
					// (From one key to the next once the finger is up again, not in a single frame.)
					const double Key = std::floor(At)*2.39996, Next = Key+2.39996, On = Ease((Part-.55)/.45);
					H.At.X += Much*(Do == EDo::Press ? 4.5 : 2.6)*Mix(std::sin(Key), std::sin(Next), On)*.8;
					H.At.Z += Much*(H.In == EFrame::Work && std::abs(H.Palm.Y) > .5 ? 3.4 : 0.)*Mix(std::cos(Key), std::cos(Next), On);
				}
				if (Do == EDo::Type && O.In == H.In) { O.At = O.At+O.Palm*(Much*Deep*std::pow(std::sin(T*2.6+1.), 8.)); }
				break;
			}
			case EDo::Write:
				H.At.X += Much*(1.8*std::sin(T*.9)+.4*std::sin(T*9.)); H.At.Y += Much*(.35*std::sin(T*11.3)-.8*std::sin(T*.31));
				break;
			case EDo::Turn: // a screw: the wrist winds and slips back
			{
				const double Phase = std::fmod(T, .92)/.92, Wind = Phase < .6 ? Ease(Phase/.6) : 1.-Ease((Phase-.6)/.4);
				const FVec Axis = H.Point == EPoint::Tip ? GripAxis(H, Hand) : H.Finger;
				Swing(H, Axis, Much*.95*(Wind-.5));
				break;
			}
			case EDo::Ratchet:
			{
				const double Phase = std::fmod(T, 1.04)/1.04, Pull = Phase < .62 ? Ease(Phase/.62) : 1.-Ease((Phase-.62)/.38);
				const double Set = std::fmod(T, 5.2), Rest = 1.-.8*Ease((Set-4.16)/.26)*Ease((5.2-Set)/.26), A = Much*Rest*(Pull-.35);
				H.At.X += Hand*5.5*A; H.At.Y -= 4.5*A; H.At.Z -= 3.5*A; Swing(H, {0.,1.,0.}, Hand*.34*A);
				B.Turn += Hand*.04*A; B.Lean += .015*A;
				break;
			}
			case EDo::Weld:
				// Slow along the seam, with a hand that is never perfectly steady.
				H.At.X += Much*(4.5*std::sin(T*.42)+.18*std::sin(T*8.3)); H.At.Z += Much*(.22*std::sin(T*6.1+.4)+.6*std::sin(T*.8));
				break;
			case EDo::Scan:
				H.At.X += Much*11.*std::sin(T*1.05); H.At.Z += Much*4.*std::sin(T*.62+.8); B.Turn += Much*.07*std::sin(T*1.05); B.Glance += Much*.12*std::sin(T*1.05-.25);
				break;
			case EDo::Sweep:
			{
				// A push across the front and a lighter one back, shifting ground a little each time.
				const double Way = T*2.35, S = std::sin(Way);
				H.At.X -= Much*Hand*7.*S; H.At.Y += Much*3.*std::cos(Way); O.At.X += Much*Hand*2.*S;
				Swing(H, {0.,1.,0.}, Much*Hand*.20*S);
				B.Turn -= Much*Hand*.13*S; B.Side += Much*Hand*.35*S; B.Lean += Much*.02*std::cos(Way);
				break;
			}
			case EDo::Speak: case EDo::SpeakBoth:
			{
				// Beats on the words: a lift and a turn of the palm, never regular.
				const double Beat = std::pow(std::max(0., std::sin(T*3.1+.6*std::sin(T*1.3))), 2.), Slow = std::sin(T*1.1+.5);
				const auto Talk = [&](FHand& G, double Side, double Share)
				{
					G.At.Z += Share*(5.*Beat+1.6*Slow); G.At.X += Share*Side*(3.5*Slow+2.*Beat); G.At.Y += Share*(3.*Beat);
					Swing(G, {0.,1.,0.}, -Side*Share*.38*Beat); Swing(G, {0.,0.,1.}, -Side*Share*.16*Slow);
				};
				Talk(H, Hand, Much);
				if (Do == EDo::SpeakBoth) { Talk(O, -Hand, Much*.8); }
				B.Nod += Much*.05*Beat; B.Lean += Much*.02*Beat; B.Turn += Much*.03*Slow;
				break;
			}
			case EDo::Brush:
				H.At.Y += Much*3.6*std::sin(T*6.4); H.At.X += Much*3.*std::sin(T*.9);
				break;
			case EDo::Scratch:
				H.At.Z += Much*.9*std::sin(T*13.); H.Close = std::min(1., H.Close+Much*.12*std::sin(T*13.));
				break;
			case EDo::Fit:
			{
				const double A = Much*std::sin(T*3.3)*(.55+.45*std::sin(T*.83+.6)), C = Much*std::sin(T*2.3+.9);
				Swing(H, {0.,1.,0.}, .30*A); H.At.Y += .9*A; H.At.Z += .8*C;
				Swing(O, {0.,1.,0.}, -.18*A); O.At.Z += .5*C; O.At.X += .5*A;
				break;
			}
			case EDo::Shake:
				H.At.Z += Much*2.6*std::sin(T*17.); H.At.Y += Much*1.2*std::sin(T*17.+.6); O.At.Z += Much*2.2*std::sin(T*17.);
				break;
			case EDo::Rub: // one palm along the other
			{
				const double A = Much*2.7*std::sin(T*9.2)*(.65+.35*std::sin(T*1.3));
				H.At = H.At+H.Finger.Unit()*A; O.At = O.At-O.Finger.Unit()*A; B.Lean += Much*.006*std::sin(T*9.2);
				break;
			}
			case EDo::Slap: // past one another and back, the dust off them
			{
				const double A = std::sin(T*11.5), Near = Much*(1.6-1.6*std::abs(A));
				H.At.Z += Much*4.6*A; O.At.Z -= Much*4.6*A; H.At.X += Near*Hand; O.At.X -= Near*Hand;
				break;
			}
			case EDo::Grind: // along the seam under a steady push, the tool trembling in both hands
				H.At.X += Much*(6.*std::sin(T*.55)+.12*std::sin(T*47.)); H.At.Z += Much*(1.1*std::sin(T*.9)+.12*std::sin(T*53.+1.));
				B.Lean += Much*.02*std::sin(T*.7); B.Side += Much*.25*std::sin(T*.55);
				break;
			case EDo::Heave: // takes up the slack, throws their weight on it, gives, sets again
			{
				const double Phase = std::fmod(T, 2.1)/2.1, In = Ease(Phase/.16), Pull = Ease((Phase-.14)/.40), Off = 1.-Ease((Phase-.66)/.30);
				const double A = Much*(.18*In+.82*Pull)*Off, Strain = Much*Pull*Off*std::sin(T*31.)*.14;
				H.At.X += Hand*7.*A; H.At.Y -= 3.*A; H.At.Z -= 7.*A+Strain; Swing(H, {0.,1.,0.}, Hand*.42*A);
				B.Lean += -.13*A+.05*Much*In*(1.-Pull); B.Stoop += .10*A; B.Turn += Hand*.12*A; B.Side += Hand*.45*A; B.Nod += .10*A;
				break;
			}
			case EDo::Paint: // long strokes up and down, each a little further along
			{
				const double Way = std::sin(T*1.75), Along = 9.*std::sin(T*.23+.3);
				H.At.Z += Much*11.*Way; H.At.X += Much*(Along+.8*std::cos(T*1.75));
				B.Stoop = std::max(0., B.Stoop-Much*.07*Way); B.Nod -= Much*.09*Way; B.Turn += Much*Hand*.006*Along;
				break;
			}
			case EDo::Buff: // round and round
			{
				const double X = Much*6.2*std::cos(T*4.6), Z = Much*5.2*std::sin(T*4.6), Along = Much*6.*std::sin(T*.5);
				// (The other palm goes round with it where both lie on the one cloth.)
				const double Both = O.In == H.In ? Ease((19.-(O.At-H.At).Size())/6.) : 0.;
				H.At.X += X+Along; H.At.Z += Z; O.At.X += Both*(X+Along); O.At.Z += Both*Z;
				B.Side += Much*.12*std::cos(T*4.6-.4); B.Lean += Much*.012*std::sin(T*4.6);
				break;
			}
			case EDo::Coil: // an arm's length is drawn up from the side and laid over the others
			{
				const double Phase = std::fmod(T, 1.7)/1.7, Down = .5-.5*std::cos(2.*Pi*Phase), Out = std::sin(2.*Pi*Phase);
				H.At.X += Much*Hand*(19.*Down); H.At.Z -= Much*(17.*Down-3.5*Out); H.At.Y += Much*5.*Out;
				Swing(H, {0.,1.,0.}, -Hand*Much*.35*Down);
				B.Turn += Much*Hand*.07*Down; B.Side += Much*Hand*.30*Down; O.At.Z -= Much*.9*Down;
				break;
			}
			case EDo::Mop: // out in front in a long eight, and drawn back
			{
				const double Way = T*1.55, S = std::sin(Way), D = std::sin(2.*Way);
				H.At.X -= Much*Hand*9.*S; H.At.Y += Much*4.5*D; O.At.X += Much*Hand*2.4*S;
				Swing(H, {0.,1.,0.}, Much*Hand*.24*S); Swing(H, {1.,0.,0.}, -Much*.07*D);
				B.Turn -= Much*Hand*.15*S; B.Side += Much*Hand*.45*S; B.Lean += Much*.045*D;
				break;
			}
			case EDo::Toss: // forward, up at the lip, and caught
			{
				const double Phase = std::fmod(T, .95)/.95, A = Much*std::sin(2.*Pi*Phase), C = Much*(.5-.5*std::cos(2.*Pi*Phase));
				H.At.Y += 4.5*A; H.At.Z += 5.5*C; Swing(H, {1.,0.,0.}, .20*A);
				B.Lean -= .015*A;
				break;
			}
			case EDo::Chop: // the point stays down and the heel comes up; the other hand gives way before it
			{
				const double Set = std::fmod(T, 2.9), On = 1.-Ease((Set-2.1)/.2)*Ease((2.9-Set)/.2), Up = Much*On*std::pow(.5+.5*std::sin(T*17.5), 1.4);
				H.At.Z += 3.1*Up; Swing(H, {1.,0.,0.}, -.10*Up);
				const double Along = Much*3.6*(.5-std::min(Set/2.1, 1.)+Ease((Set-2.1)/.7)); // (forward again in the pause)
				H.At.X -= Along; O.At.X -= Along; B.Nod += .01*Up;
				break;
			}
			case EDo::Pat: // a squeeze, and once or twice up and down
			{
				const double A = Much*std::sin(std::min(T*7.2, 4.*Pi))*std::exp(-1.1*T);
				H.At.Z += 1.7*A; H.Close = std::min(1., H.Close+Much*.10*Ease(T/.2));
				break;
			}
			case EDo::Jab: // a finger on every point they make
			{
				const double Beat = std::fmod(T*1.45+.3*std::sin(T*.9), 1.), A = Much*std::exp(-14.*(Beat-.28)*(Beat-.28)*4.);
				H.At.Y += 5.5*A; H.At.Z -= 3.*A; Swing(H, {1.,0.,0.}, -.24*A); B.Lean += .035*A; B.Nod += .05*A;
				break;
			}
			case EDo::Swipe: // enough of that: flat, across and out
			{
				const double A = Much*(.5-.5*std::cos(std::min(T, 1.5)*2.*Pi/1.5));
				H.At.X += Hand*30.*A; H.At.Y -= 3.*A; Swing(H, {0.,0.,1.}, -Hand*.75*A); B.Turn += Hand*.12*A; B.Glance -= Hand*.08*A;
				break;
			}
			case EDo::HeadShake:
				B.Glance += Much*.20*std::sin(T*5.4)*std::exp(-.55*T);
				break;
			case EDo::Laugh: // from the belly, in bursts with a breath between them: the shoulders go with it, and it runs out
			{
				const double Out = std::exp(-.22*T), Burst = .5+.5*std::cos(T*3.6), A = Much*Out*Burst*std::sin(T*24.), Slow = Much*std::sin(T*2.3);
				B.Lean += .070*A+.10*Slow; B.Nod += -.055*A-.09*Slow; B.Side += .16*Slow; B.Tilt += .06*std::sin(T*1.7); B.Stoop += .030*A;
				H.At.Z += 2.4*A; O.At.Z += 2.2*A;
				break;
			}
			case EDo::Clap:
			{
				const double A = Much*std::abs(std::sin(T*9.))*4.6;
				H.At.X += Hand*A; O.At.X -= Hand*A; B.Lean += Much*.01*std::sin(T*18.);
				break;
			}
			case EDo::Tally: // from one thing in the row to the next, with a dip of the finger for each
			{
				const double At = T*1.55, On = Ease((At-std::floor(At))/.45), Part = At-std::floor(At), Dip = std::sin(Pi*std::clamp((Part-.35)/.5, 0., 1.));
				H.At.X += Much*(2.6*(std::floor(At)+On)-6.); H.At.Z -= Much*2.6*Dip; H.At.Y += Much*1.4*Dip; H.Finger.Z -= Much*.12*Dip; B.Nod += Much*.022*Dip;
				break;
			}
			case EDo::Tremble:
				H.At.Z += Much*.22*std::sin(T*29.); O.At.Z += Much*.2*std::sin(T*27.+1.); B.Lean -= Much*.012*std::sin(T*1.9);
				break;
			default: break;
			}
		}

		/** The long axis of what the working hand holds, in the directions its place is given in. */
		FVec GripAxis(const FHand& H, double Hand) const
		{
			const FGrip& Grip = GripOf(Shown.Item[Hand > 0. ? 1 : 0]);
			const FVec F = H.Finger.Unit(), P = (H.Palm-F*H.Palm.Dot(F)).Unit(), T = Hand > 0. ? F.Cross(P) : P.Cross(F);
			return (F*Grip.Z.X+P*Grip.Z.Y+T*Grip.Z.Z).Unit();
		}

		static constexpr double Long = 29., Hurry = 78.; // (a bottle; and how fast a hand goes when nothing presses, cm/s)

		double Roll()
		{
			Dice ^= Dice << 13; Dice ^= Dice >> 17; Dice ^= Dice << 5;
			return (Dice&0xffffffu)/double(0x1000000);
		}

		FShown Shown;
		FStep Aim{};
		FHand Goal[2];
		FBody From;
		FVec Places[3];
		int Step = 0, Before = -1;
		bool Reached = false, bEnding = false, bPutBack = false, bTookUp = false, bGone = false;
		std::uint16_t Pocketed = 0; // (GetR, GetL: what came out of a pocket)
		std::uint16_t Below = 0;    // (PutR, PutL: what came up from under the counter and is still to be set out)
		double Into = 0., Travel = .5, Stay = 1., Tempo = 1., Size = 1., Drift = 0.;
		std::uint32_t Dice = 1;
		const FTake* Take = nullptr; // whoever did this act before a camera
		const FTake* Under = nullptr; // the recorded body under the step they are at
		bool bBegins = true, bAsks = false; // the first step of an act is still to be chosen a clip for
		bool bTaking = false, bDone = false; // the body goes by that clip now; it went to its end
		double Way[2] = {0., 0.}, Rate = 1., Start = 0., StopFor = 0.;
	};
}
