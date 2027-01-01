#pragma once

#include "CoreMinimal.h"
#include "SpacePassBy.h"
#include "SpaceBodyHang.h"
#include "SpaceDaily.h"
#include "SpaceDailyFeel.h"

class ASpaceNpc;
class USceneComponent;
class USpaceAnimInstance;
struct FSpaceDailyPose;

/**
 * What somebody does with an ordinary moment: which of the acts in SpaceDaily.h, for how long, with what in
 * their hands and where it stands when they put it down. Chosen by who they are, where they are and what the
 * people beside them are doing. Everything here gives way at once to an alarm, and soon to somebody's company.
 * -PriorDaily leaves it all out.
 */
struct FSpaceDailyLife
{
	enum class EWhere : uint8 { None, Walk, Stand, Panel, Floor, Table, Bench, Counter, Staff, Chat, Watch, Shop, View, Shrine, Cart, Rail, Wall, Heels, Ledge };

	FSpaceDailyLife();
	~FSpaceDailyLife();
	FSpaceDailyLife(const FSpaceDailyLife&) = delete;
	FSpaceDailyLife& operator=(const FSpaceDailyLife&) = delete;

	/** Once a tick, before anything decides what is in the hands. Clears Held where that is settled here.
	 * True while they carry their rifle at ease: nothing else may hold it. */
	static bool Tick(ASpaceNpc& Who, USpaceAnimInstance& Pose, double Dt, double Speed, bool bArmed, FName& Held);

	/** For the tests: these and nothing else, one after the other, each for so long. Work: the middle of the job. */
	static void Script(ASpaceNpc& Who, const TArray<SpaceDaily::EAct>& Acts, double Each, const TOptional<FTransform>& Work);
	/** A round to go: that on the way, those one after the other (each for so long) wherever they stop. None: their hands are their own. */
	static void Duty(ASpaceNpc& Who, SpaceDaily::EAct Moving, TArray<TPair<SpaceDaily::EAct, double>>&& There, const TOptional<FTransform>& Work);
	/** The share of a turn that is made this frame: begun gently, and never quicker than people turn. A fixed share of what was left
	 * made the first frame of every turn on the spot a snap of 13 degrees. */
	static double EaseTurn(ASpaceNpc& Who, double Left, double Share, double Dt, bool bArmed = false);
	/** Turns Dir and eases Speed so that they go by whoever is on their way with a hand's breadth between the shoulders. True while they do. */
	static bool PassBy(ASpaceNpc& Who, FVector& Dir, double& Speed, double Dt);
	static bool GoesRound(const ASpaceNpc& Who);
	/** At a counter, at their work or in company, and standing: whoever comes along keeps clear of them, and does not push them along the counter. -PriorShove: as it was. */
	static bool StaysPut(const ASpaceNpc& Who);
	/** They have got no further for a while and squeeze by, whoever stands there. */
	static bool Squeezes(const ASpaceNpc& Who);
	/** The last steps up to the board they serve at: closer to it than anybody walks past a thing. */
	static bool GoesUpClose(const ASpaceNpc& Who);
	/** About to set off while others come by just there: they are let past first. */
	bool LetsPast(const ASpaceNpc& Who, double Dt);
	/** Whether somebody standing has to feel for the floor again: only after a move, and now and then. Tell: it was found level where they are. */
	bool FeelsForFloor(const ASpaceNpc& Who, double Now) const;
	void FloorIsLevel(const ASpaceNpc& Who, double Now);
	static bool Under(const ASpaceNpc& Who, struct FHitResult& Hit);
	/** They have somebody or something of their own to face: talk, a round, a line. (A second pair that some older rule made of them turned them right round between two people.) -PriorTwoTalks */
	bool Taken(const ASpaceNpc& Who) const;
	/** The speed their body is to show: none while something stops them. They marched on the spot before it, and changed between going and standing four times a second. -PriorOnTheSpot */
	double Shown(double Told, double GotCm, double Dt);
	double NoWayFor = 0., SomeWayFor = 0.; bool bNoWay = false;
	double InLineTill = -1.; // waiting in a line at a counter: nobody works there, or stretches their arms into the one before them
	double LineIn = 0., LineLook = 0., LineLean = 0., LineSide = 0.; // waiting there: until the next look about, where to, and which foot they stand on
	/** For the town that brings people in and out: the player had them before their eyes just now. */
	void NoteInView(double Now) { InViewAt = Now; }
	/** Nobody misses them: not seen for twenty seconds, and at no post. */
	bool MayVanish(double Now) const { return Now-InViewAt > 20. && !bDuty && !bOrders; }
	/** How far off whoever looks is: the player, or the lens where that stands nearer. */
	static double SeenCm(const ASpaceNpc& Who);
	/** Every frame while a shot has them startled, down on the ground or running: their mood is still calm then. */
	static void Frightened(ASpaceNpc& Who);
	static const TArray<FSpaceDailyLife*>& All();
	static const FSpaceDailyLife* Of(const ASpaceNpc& Who);

	/** Said by whoever they are with (SpaceDailyStreet.h). */
	void Join(const bool bWith, const bool bSpeaks, const bool bShop) { bInCompany = bWith; bSaying = bSpeaks; bAtShop = bShop; if (!bWith) { bCross = bResting = false; } }
	bool Company() const { return bInCompany; }
	/** In a talk, and whose turn it is: with a friend, in a group in the street, with the player. Not who only rests or looks at a shop with somebody. */
	enum class ETalk : uint8 { None, Speaks, Listens };
	static ETalk TalkOf(const ASpaceNpc& Who);
	/** In a talk, on their feet, both hands empty and nothing for them to do: the captured gestures of a talk may play. */
	static bool FreeForTalk(const ASpaceNpc& Who);
	bool OnDuty() const { return bDuty; }
	/** What an act takes up stands there before they come for it. False: it stands there already. */
	static bool LayOut(ASpaceNpc& Who, SpaceDaily::EAct Take, const FTransform& Work);
	static const ASpaceNpc* MakeWay(const ASpaceNpc& Who, const FVector& Place);
	bool LaidOut() const { return Left.ContainsByPredicate([](const FThing& T) { return T.bLaid && T.Part.IsValid(); }); }
	/** Out in the rain with nothing overhead. */
	bool Wet() const { return bWet; }
	/** While an act is about something, it alone says where they face: whoever else would turn them gets the head, up to sixty degrees. */
	static void Own(ASpaceNpc& Who, FVector& Want, double Speed, double Dt, bool bArmed);
	/** For the tests: which way every place of a town looks, and at what. */
	/** She is about to leave: somebody sits at her helm. */
	static bool Going(const class ASpaceShip& Ship);
	static inline bool bHelmTaken = false; // for the tests: as if somebody sat at every ship's helm
	/** Along with a ship they were shut into; true while she has them, and nothing else is to move them. */
	bool Ride(ASpaceNpc& Who, double Dt);
	bool Riding() const { return bRides; }
	/** The ship whose deck a person stands on in flight: one of her crew, or somebody riding along. */
	static const class ASpaceShip* DeckOf(const ASpaceNpc& Who);
	/** Whether somebody calm is to be felt for on what is built: for a moment as they come near enough to be seen before long, and not again while they stay near. */
	static bool ToSettle(ASpaceNpc& Who, double Dt);
	double SettleFor = -1.; // how much longer; below nought, not come near yet
	/** The floor of a place somebody is to stand or sit at, as built. False: there is only the bare land below it, and the place is no good. */
	static bool SlotFloor(const ASpaceNpc& Who, FVector& Entry, bool bSeat);
	static const ASpaceNpc* WhoStands(const ASpaceNpc& Who, const FVector& At, double Within);
	/** The end of their walk is where somebody stands by now: beside them. */
	static void Beside(ASpaceNpc& Who);
	static void CountPlaces(class ASpaceSite& Site, const FString& Called = FString());
	/** With -EveryPlace: every site of the worlds in turn, those far off built for the count and taken away again. */
	static void CountEverywhere(UWorld& World);
	/** Something big in each hand: nobody sits down so. */
	bool Laden() const;
	/** What their face has a reason for just now (SpaceDailyFeel.h). None: it is quiet. */
	SpaceDaily::FFeel Feeling() const;
	/** How far what they carry reaches past the shoulder, cm: who goes round somebody goes round that as well. */
	double Beyond() const;
	/** How much quicker than their usual pace: some run for it, some never do. */
	double Haste() const;
	/** This now, for so long, whatever they were doing. */
	void Once(SpaceDaily::EAct Act, double Seconds);
	/** Through this one clip from its beginning, if their hands are free. */
	bool Follow(const SpaceDaily::FTake* Clip);
	double Chance() { return Roll(); }
	/** Nothing in them and nothing asked of them. */
	bool FreeHands() const;
	/** Nothing to smile about: a weapon is out, or there are words. */
	bool Tense() const;
	/** How much they are laughing out loud, for the face. */
	static double Mirth(const AActor* Whose);
	double SinceShop = 1.e6; // seconds since they stood before goods or at a counter
	/** Something the two of them do (SpaceDailyPair.cpp): Work is half way between them, X towards the other. False if it cannot be now. */
	bool With(SpaceDaily::EAct Act, double Seconds, const FTransform& Work, bool bFetch);
	SpaceDaily::FRoutine& Hands() { return Routine; }
	/** What the one has in the right hand is in the other's from now on. */
	void GiveTo(FSpaceDailyLife& Other);
	void Enough(double Seconds) { For = FMath::Min(For, Seconds); }
	/** They tell something by a captured clip. */
	bool ByTale() const { const SpaceDaily::FTake* Of = Routine.Now().Clip.Of; return Of && Of->bTells; }
	/** Out of the way for a while: against a wall, at a rail, down on their heels, on the edge of something High above the floor. None: up again. */
	void RestAt(EWhere As, const TOptional<FTransform>& Work, double High);
	/** The two are at odds: they talk like it. */
	bool bCross = false;
	/** On their way to a rest by themself, at it, or on the way back: nobody to talk to. */
	bool bResting = false;
	/** Down beside somebody they know. */
	bool bFriend = false;
	/** A nod, over whatever else they are at. */
	void Nod() { if (Nodding <= 0.) { Nodding = .85; } }
	/** The way to it, with an arm out to where it really is, in the middle of being asked. */
	void ShowWayTo(const FVector& Where);
	static void PointOut(const ASpaceNpc& Asked, const FVector& Where);
	// What they make of the player (SpaceDailyNotice.cpp).
	bool AtWork() const { return bWork || bDuty; }
	/** In a call, with the hand up at the ear just now. */
	/** Off until filmed (-CupToSeat): who comes to a table brings a cup, sits down with it and sets it before them. */
	static bool CupToSeat();
	bool WithCup() const { return Act() == SpaceDaily::EAct::CarryCup; }
	bool HandAtEar() const { return Act() == SpaceDaily::EAct::CallEar && Routine.StepIndex() >= 0 && Routine.StepIndex() <= 3; }
	/** Whether they look at the player just now, who is near and before them: a look, and then on with their own affairs. */
	bool MeetsEye(const ASpaceNpc& Who, double Now);
	double EyeTill = -1., EyeFrom = -1.; // one look, and when the next may begin
	/** Goods they go by: slower for a few steps, with their head to them. */
	FVector GlanceAt = FVector::ZeroVector;
	double GlanceFrom = -1., GlanceTill = -1.;
	/** They stand where their hand reaches the goods: up with one of them, sooner than anything else. */
	bool bPicks = false;
	bool bPlain = false; // seen from far off already, as a figure with nothing in their hands: nothing is in them all at once
	bool Glances(double Now) const { return Now < GlanceTill && !Laden(); }
	double RoomClose = 0., RoomLeft = 0., RoomWait = 0.; FVector RoomWay = FVector::ZeroVector; bool bRoomAsked = false; // (by somebody else than the player)
	double NodWait = 0., Shy = 0., Backed = 0., Calm = 0., Wary = 0., WaryWait = 0.;
	/** Which way the head is drawn, to the right of ahead, over whatever they are at. For this frame. */
	FVector LevelAt = FVector::ZeroVector;
	TWeakObjectPtr<const UPrimitiveComponent> LevelOn;
	double LevelTill = -1., LevelOff = 0., InViewAt = -100.;
	double Apart_ = 1.;    // of their pace, for whoever walks before them on the same way
	double LetFor = 0.; // how long they have let others past before setting off
	double Heed = 0., Heeding = 0.;
	bool Nods() const { return Nodding > 0.; }
	double Still = 0.; // so long nothing new is begun: something is to happen between them and somebody else
	double StreetWait = 0.;
	/** A ship on the move overhead: those who are free to look at it do. */
	static bool ShipOver(const ASpaceNpc& Who, FVector& Where);
	/** The player stands in their way and stays there: after a moment they walk round. True while they may go on. (They used to
	 * stop a step away and look at the player for as long as it took: whole streets of them did.) -PriorStandOff: as it was. */
	bool StepRound(ASpaceNpc& Who, const FVector& Other, const FVector& Ahead, double Dt);
	/** For the tests: the player is only there to hold the lens, and nobody takes any notice. */
	static inline bool bNobodyThere = false;
	/** On their way, but something of theirs still stands behind them: which way they turn for it. */
	bool TurnsBack(FVector& Look) const { if (!Fetching) { return false; } Look = FetchLook; return true; }

	SpaceDaily::EAct Act() const { return Routine.Act(); }
	const SpaceDaily::FRoutine& Plan() const { return Routine; }
	const FSpaceDailyPose& Shown() const { return *Out; }
	const USceneComponent* Thing(int32 Hand) const;
	/** What they have set down and not taken up again. */
	TArray<TPair<SpaceDaily::EItem, const USceneComponent*>> SetOut() const;
	/** At a stall whose counter cannot be felt. */
	bool NoBoard() const { return bNoBoard; }
	/** How far they are in something that has nothing to do with what is before them (an elbow held, a hand on the hip), 0..1: the place wants no hand then. */
	double HandsOwn() const;
	/** A load they are fetching or have (SpaceCarryLife.h): the hands are for that alone. */
	TSharedPtr<struct FSpaceCarryErrand> Errand;
	double SkyWait = 0.; // until they look up again
	mutable int32 AimSlot = INDEX_NONE; // a place in the plan they are at, and what it is for
	mutable EWhere Aim = EWhere::None;

	/** How far off their own way they go in this frame to get round somebody, radians to the right. */
	double Slants() const { return PassFrame && GFrameCounter-PassFrame < 3 ? Passing.Slant : 0.; }

private:
	struct FThing
	{
		SpaceDaily::EItem Item = SpaceDaily::EItem::None;
		int32 At = 0;          // 0 and 1 the hands, left first; 2 to 4 put down
		int32 Side = 0;
		TWeakObjectPtr<USceneComponent> Part;
		FQuat Lies = FQuat::Identity; // put down, against the job's own directions
		double Since = 0., Slides = .12; // (how long it takes to where it is to stand)
		double Over = 0.;             // from one hand into the other: how long until it lies right in the new one
		SpaceDaily::FVec Home;                    // its place on the table, from the middle of the job
		FVector Goes = FVector::ZeroVector; // set down on the floor: where, against the base
		bool bLaid = false;           // stood ready there by somebody else, for them to take up
		bool bFalls = false;          // let go of in a fright: from here, and turned this way
		FVector Was = FVector::ZeroVector;
		FQuat Held = FQuat::Identity;
		bool bFelt = false;           // looked at since it was put down: that there is something under it
		SpaceBody::FHang Hang;        // how a bag swings from the hand (SpaceBodySwing.h)
	};

	// Which way they face (SpaceDailyFacing.cpp).
	enum class EAbout : uint8 { None, Thing, Behind, Somebody };
	bool InPlace(ASpaceNpc& Who, EWhere At, double Dt);
	bool UpTo(ASpaceNpc& Who, const FVector& Place, double Short, double Dt);
	int32 Ups = 0; double UpFor = 0.; // how often they have gone up to a place they had stopped short of
	int32 Stepped = INDEX_NONE; // the place they have already been sent back to
	void Settle(const ASpaceNpc& Who, EWhere At);
	void See(const ASpaceNpc& Who, EWhere At, double Speed);
	void LookRound(ASpaceNpc& Who);
	/** Whoever stands on a ship's deck or ramp when she goes comes down to the ground: they used to hang there and work on in the air. */
	void Afoot(ASpaceNpc& Who, double Dt);
	/** For the films (-PlaceFacing, -BodyTape): whoever stands with both soles more than 5 cm off the ground that is under each of them, for over a second. */
	void Soles(const ASpaceNpc& Who, double Speed);
	double SolesAt = 0., OffSince = -1.; bool bOffTold = false;
	TWeakObjectPtr<const AActor> Deck;
	/** Off a ship whose helm somebody has taken. (SpaceDailyAshore.cpp) */
	void Ashore(ASpaceNpc& Who, double Dt);
	double LeavesFor = 0., NoticedFor = 0.; // on the way off her; and since they noticed
	TWeakObjectPtr<class ASpaceShip> Rides;  // shut in as she left: along with her to the next port
	bool bRides = false, bRests = false, bOffAnyway = false;
	FVector DeckM = FVector::ZeroVector, WallM = FVector::ZeroVector, WallFace = FVector::ForwardVector; // where they stand in her, and where they are going to
	double FeltAt = 0., Falls = 0., Ground = 0.; // (Falls: cm a second; Ground: so far below them)
	EAbout About = EAbout::None;
	SpaceDaily::EAct Seen = SpaceDaily::EAct::None;
	FVector Wished = FVector::ZeroVector, Front = FVector::ZeroVector, ThingAt = FVector::ZeroVector, PostAt = FVector(1.e9), FaceWas = FVector::ZeroVector; // (Front and ThingAt against the town)
	bool bFronts = false;
	double Turned = 0., Idles = 0., CaughtFor = 0.;

	EWhere Where(const ASpaceNpc& Who, double Speed) const;
	/** Keep: only what goes on with the things already in their hands. */
	SpaceDaily::EAct Choose(const ASpaceNpc& Who, EWhere Place, bool bUnseen, bool bKeep = false);
	void Start(SpaceDaily::EAct Act, bool bFetch, bool bKeep);
	/** Somebody waiting across the counter for what is about to be handed over. */
	FSpaceDailyLife* Buyer(const ASpaceNpc& Who) const;
	void SetDown(const ASpaceNpc& Who, FThing& Thing) const;
	/** Out of an opened hand to the floor, and there it lies. -PriorCupKept. */
	bool LetFall(const ASpaceNpc& Who, FThing& Thing) const;
	bool bFright = false;
	bool Survey(const ASpaceNpc& Who, EWhere Place);
	void Carry(ASpaceNpc& Who, double Dt);
	/** Back on the table it came from, if the hand is still over it. */
	bool Lands(FThing& Thing) const;
	bool TakesAlong(const ASpaceNpc& Who);
	SpacePassBy::FPass Passing; // whoever they are going round
	uint64 PassFrame = 0; double PastLensTill = -1.;
	static void Standers(const ASpaceNpc& Who, const FVector& Dir, double Far, double Wide, double Moves, TArray<ASpaceNpc*, TInlineAllocator<24>>& Whom, TArray<SpacePassBy::FStander, TInlineAllocator<24>>& At);
	static void RoundThem(ASpaceNpc& Who, FSpaceDailyLife& Life, const FVector& Dir, double Dt);
	static double LetsThem(ASpaceNpc& Who, FSpaceDailyLife& Life, const FVector& Dir, double Speed, double Dt);
	double KnotLook = 0.; // until they look again whether people stand across their way
	double LacksFor = 0.; // how long there has been too little room to get by
	double GapWait = 0., GapGone = 9., GapPace = 1.e3; bool bGapAsked = false; // two who talk were asked for half a pace, and they wait for it
	/** On their way, and no further than a foot from there for so long. */
	FVector StillAt = FVector::ZeroVector;
	double StillFor = 0.;
	int32 StillAsked = 0;
	/** Somebody stands in their way for good: first a step aside is asked of them, then past them with a shoulder drawn back, then back again. True: turned back. */
	bool GetOn(ASpaceNpc& Who, const FVector& Dir, double Dt);
	uint64 FrightFrame = 0;
	/** A bag or a tool box they stood down themself, within a step: its number in Left. */
	int32 Dropped(const ASpaceNpc& Who) const;
	/** What they are about to put on a board goes beside what others have there, not into it. */
	void MakeRoom(const ASpaceNpc& Who);
	/** Stops and takes it up again. True while the hands have to let go of something else first. */
	bool Fetch(ASpaceNpc& Who, double Dt);
	bool Serve(ASpaceNpc& Who, double Dt);
	void ClearUp(const ASpaceNpc& Who, bool bAll);
	double Roll();

	SpaceDaily::FRoutine Routine;
	TSharedPtr<FSpaceDailyPose> Out;
	TArray<FThing> Things, Left;
	TWeakObjectPtr<const ASpaceNpc> Self;
	EWhere Place = EWhere::None;
	double Settled = 0.;       // how long they have been where they are
	double Wait = 0., For = 0.;
	SpaceDaily::EAct Last[3] = {};
	bool bBagDown = false; // it stands beside their foot for a while (-PriorBagWaits)
	TMap<SpaceDaily::EAct, double> Did; // when they last began it, by their own clock (-PriorOnceOnly)
	uint32 Dice = 1;
	FTransform WorkLocal = FTransform::Identity; // against whatever the place is built on
	SpaceDaily::EAct GroundFor = SpaceDaily::EAct::None; // the job the ground was last measured for
	TWeakObjectPtr<USceneComponent> Base;
	bool bWork = false;
	// The last board looked over, and what came of it.
	EWhere SurveyedAs = EWhere::None;
	double SurveyedAt = 0.;
	FTransform SurveyWork = FTransform::Identity;
	FVector SurveyFrom = FVector::ZeroVector, SurveyFacing = FVector::ZeroVector;
	bool bSurveyFound = false;
	int32 Hat = -1; // a brim: -1 not looked at yet
	bool bNoBoard = false; // nothing in front of them that a hand could be laid on
	double Clock = 0.;
	bool bCupFirst = false; // they come into being on their way to a table

	TArray<SpaceDaily::EAct> Orders;
	double Each = 0.;
	int32 Order = 0;
	bool bOrders = false;

	TArray<TPair<SpaceDaily::EAct, double>> Stops;
	SpaceDaily::EAct Moving = SpaceDaily::EAct::None;
	int32 Stop = -1;
	double StopFor = 0.;
	bool bDuty = false;
	double Expects = 0.; // at a counter: somebody is bringing them something
	bool bWasTalking = false;
	int32 Fetching = 0;  // 1 turning to it, 2 bent for it
	double FetchFor = 0., Rose = 1.e6, Astray = 0.; // (Rose: since they sat)
	bool bWet = false;
	double SkyAt = 0.; // when they next look whether anything is overhead
	double HeldUp = 0., HeldAt = -10., RoundFor = 0.; // by somebody in the way: how long, when last, and how long they are still going round
	double Turning = 0.; // how fast they turn on the spot, radians a second
	FVector FetchLook = FVector::ZeroVector;
	bool bInCompany = false, bSaying = false, bAtShop = false;
	EWhere RestAs = EWhere::None;
	FVector Yonder = FVector::ZeroVector;
	double Telling = 0., Swing = 0.;
	double Low = 1., Nodding = 0.; // (Low: how far down the edge they sit on is, for LedgeEdge and its like)
};
