#pragma once

#include "CoreMinimal.h"

class ASpaceNpc;
class APawn;
class ASpaceShip;

/**
 * What walkers do with one another and with what they pass: they stop before a shop front, two who meet have a word,
 * a third comes up, and some walk side by side. Each goes on with the way they were on afterwards, one a moment after
 * the other. Their hands are FSpaceDailyLife's. -PriorStreetCompany leaves it out.
 */
struct FSpaceDailyStreet
{
	/** Once a tick for somebody on their feet with nothing more pressing. True when their step and their look are settled here. */
	static bool Tick(ASpaceNpc& Who, double Dt, bool bMayStop, double& Speed, FVector& Look);
	/** The two keep company, so neither steps round the other as they would round a stranger. */
	static bool Together(const ASpaceNpc& A, const ASpaceNpc& B);
	/** Of two or three out for a walk: the one whose way it is. */
	static bool Leads(const ASpaceNpc& Who);
	/** For the tests: how many stand before a shop, stand talking, and walk together just now. */
	static void Count(int32& Looking, int32& Talking, int32& Together);
	/** How many have gone to lean, sit or squat somewhere, and how many are at something with somebody just now. */
	static void CountMore(int32& Resting, int32& AtOne);

	/** Two who stand face to face, and what they do with one another (SpaceDailyPair.cpp). */
	enum class EDeed : uint8 { None, Clasp, Give, Show, Laugh };
	struct FPair
	{
		TWeakObjectPtr<ASpaceNpc> A, B; // (A begins it)
		double Next = 0., Since = 0., Long = 0., Held = 0., Seen = 0.;
		EDeed Deed = EDeed::None;
		bool bMet = false, bSecond = false, bGiven = false;
		int32 Done = 0;
	};
	static void Deeds(FPair& Pair, double Dt);
	/** Whoever comes to somebody greets them once they face each other, not on the last step with the back still to them (-GreetFaced, until a film has shown it better). */
	static bool GreetsFaced();
	/** For those who stand in a pair of places made for it. */
	static void DeedsAt(ASpaceNpc& A, ASpaceNpc& B, double Dt);
	/** For the tests: this, now. */
	static bool Begin(FPair& Pair, EDeed Deed);

	/** For the tests: off to whatever there is to rest on that way, for so long. bHeels: down on them against a wall, not leaning. */
	static bool Rest(ASpaceNpc& Who, const FVector& Toward, double Seconds, bool bHeels);
	/** For the tests: two who are talking where they stand; and somebody who comes and joins them for about so long, and goes again before the two do. */
	static bool Gather(ASpaceNpc& A, ASpaceNpc& B, double Seconds, int32 Topic = 11, bool bOnTogether = false);
	/** Two who are out together: A goes their own way, B beside them. */
	static bool SideBySide(ASpaceNpc& A, ASpaceNpc& B, double Seconds);
	/** One more on the other side of whoever leads the two. */
	static bool AThird(ASpaceNpc& Lead, ASpaceNpc& Who);
	static bool JoinIn(ASpaceNpc& Who, const ASpaceNpc& With, double Stays);
	/** Why the last one who looked for a place to rest has found none. */
	static const TCHAR* Why;
	static inline FString Felt; // how far off, low, at the hip and at the shoulder

	/** What they make of the player near them: a nod in passing; and out of the way of a weapon that is pointed at them, facing it
	 * (SpaceDailyNotice.cpp). True when their step and their look are settled here. -PriorNotice leaves it out. */
	/** For the tests: somebody at the lens in the player's place. Weapon: 0 none, 1 in the hand, 2 pointed. */
	struct FWatcher { FVector At, Aim; int32 Weapon = 0; };
	static TOptional<FWatcher> Watcher;
	static bool Notice(ASpaceNpc& Who, const APawn* Player, double Dt, bool bMayMove, double& Speed, FVector& Look);

	/** The player comes right up to somebody who only stands there: a step to the side, out of their way; and a step back from somebody
	 * who stays a hand's breadth away. Not from work, a queue or a place of their own. True while they step. -PriorLetBy leaves it out. */
	static bool GiveRoom(ASpaceNpc& Who, const APawn* Player, double Dt, double& Speed, FVector& Look);
	/** Somebody comes along Way and cannot get by Who: a step aside, if there is room for one. */
	static bool AskRoom(ASpaceNpc& Who, const ASpaceNpc& By, const FVector& Way, TConstArrayView<FVector> Only = {}); // (Only: one of these steps or none)
	/** The talk they stand in, the same number for all who are in it; 0 none. */
	static uint32 TalkOf(const ASpaceNpc& Who);

	/** Round the player's ship where she stands, and out from under her (SpaceDailyShip.cpp). Not on her decks. -PriorShipRoom leaves both out. */
	static void KeepOffShip(ASpaceNpc& Who, const ASpaceShip* Ship);
	/** bAnyway: for the tests, whether or not the rule is switched on. */
	static bool UnderShip(const ASpaceShip* Ship, const FVector& At, bool bAnyway = false);

	/** Whoever they are with (the middle of them), or the goods they stand before. False: neither. */
	static bool Before(const ASpaceNpc& Who, FVector& At, bool bGoods);
	/** Somebody who stands in company is in the way of a person who gets no further: a step to there, on their feet, if there is room. */
	static bool StepOver(ASpaceNpc& Who, const FVector& To);
	/** Whoever has got where they were going and only stands there: over to a wall or a rail near them, if there is one. True while they are at it. -PriorWaitLean leaves it out. */
	static bool Leans(ASpaceNpc& Who, double Dt);
	/** Nothing at body height between the two. */
	static bool Clear(const ASpaceNpc& Who, const FVector& From, const FVector& To);

private:
	enum class EKind : uint8 { Shop, Talk, Walk, Rest };
	struct FMember
	{
		TWeakObjectPtr<ASpaceNpc> Who;
		FVector Spot = FVector::ZeroVector; // against whatever the place is built on
		double Leave = 0.;                  // how long after the end they go
		double Stuck = 0., Behind = 0., Feels = 0., Halted = 0.; // feels: until they next look whether there is room beside the one they walk with; halted: how long that one has stood
		double Wants = 0.; bool bComes = false; // how long they have been turned well away from where the other looks, and that they are turning there (-PriorRoundTogether: off)
		bool bThere = false, bGone = false, bWaved = false, bFelt = false; // felt: the ground they stand on has been looked at
	};
	struct FGroup
	{
		EKind Kind = EKind::Talk;
		TArray<FMember, TInlineAllocator<3>> Members;
		TWeakObjectPtr<USceneComponent> Base;
		FVector Focus = FVector::ZeroVector;
		double Left = 0., Turn = 0., Side = 62., Seen = 0.;
		int32 Speaker = 0, Line = 0, Topic = 0;
		bool bTogether = false; // they walk on side by side
		FPair Pair;
		uint8 Told = 0;         // which of the captured talks they have had
		double Duet = 0.;       // seconds left of the one they are in
		double Walked = 0.;     // they were walking together, for so much longer
		FVector Went = FVector::ZeroVector; // the way whoever leads walked last (-PriorRoundTogether: off)
		double Turned = 0.;     // they have only just turned round: so long yet nobody drops behind
		double Drawn = 0.;      // until they may next see to how they stand
		TOptional<FVector> Next; // at a stall: the place before the goods, once whoever stands there has gone
		bool bNextReach = false;
		double Early = -1.;     // of three, one goes before the others: when so much is left
		// A rest: from a step before it backwards (or forwards) into it, and out again the same way.
		int32 As = 0, Phase = 0;
		FVector Out = FVector::ZeroVector, Ahead = FVector::ForwardVector;
		double High = 0., In = 0.;
		TWeakObjectPtr<ASpaceNpc> Friend;
	};
	/** -GoodsWait: whoever waits behind somebody at a stall steps up once the place is free. */
	static void StepUp(FGroup& Group, ASpaceNpc& Who);
	static TArray<TSharedPtr<FGroup>>& Groups();
	static bool May(const ASpaceNpc& Who);
	static void Form(ASpaceNpc& Who);
	/** Somewhere near to stand before goods: right at them if nobody is there, else a step behind. Pair: room for two. */
	static bool Goods(const ASpaceNpc& Who, bool bPair, FVector& Spot, FVector& At, bool* bReach = nullptr, FVector* Next = nullptr);
	/** Two who walk together stop at something, and go on afterwards. */
	static bool StopAt(FGroup& Group, ASpaceNpc& Lead);
	/** Eyes up from the goods now and then: to whoever sells them, who looks back, or to the friend beside them. */
	static void Ask(FGroup& Group, FMember& Me, ASpaceNpc& Who, double Dt);
	static bool Third(FGroup& Two, ASpaceNpc& Who);
	/** Those who talk stand round each other again, once whoever they made room for has gone by. */
	static void DrawUp(FGroup& Group);
	/** Whoever stands with a foot on a kerb goes a short step off it. */
	static void OffTheEdge(const FGroup& Group, FMember& Me, const ASpaceNpc& Who);
	/** The two go on as two did who really spoke with one another (SpaceDailyTakes.h), whoever has the word as the one who tells. */
	static void Duet(FGroup& Group);
	/** Else whoever has the word tells something by a clip of their own, and has the word for longer. (Only with -CaptureActs: without the clips there are none.) */
	static void Tell(FGroup& Group);
	static bool StandWith(FGroup& Group, FMember& Me, ASpaceNpc& Who, double Dt, double& Speed, FVector& Look);
	/** Whether whoever walks abreast there has to fall in behind: somebody comes towards them, the player too, or the way gets narrow. */
	static bool InTheWay(const FGroup& Group, const ASpaceNpc& Who, const ASpaceNpc& Lead, const FVector& Way, const FVector& Beside);
	static bool WalkWith(FGroup& Group, FMember& Me, ASpaceNpc& Who, double Dt, double& Speed, FVector& Look);
	/** Somewhere near to lean, to sit or to squat (SpaceDailyRest.cpp). */
	static bool Seek(ASpaceNpc& Who, const FVector* Toward = nullptr, bool bWantHeels = false);
	static bool RestWith(FGroup& Group, FMember& Me, ASpaceNpc& Who, double Dt, double& Speed, FVector& Look);
	static void Part(FGroup& Group);
	static void LetGo(FGroup& Group, FMember& Member);
};
