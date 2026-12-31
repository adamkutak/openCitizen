#pragma once

#include "CoreMinimal.h"
#include "Matrix3x4.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UAnimSequence;
class USkinnedAsset;
class UInstancedSkinnedMeshComponent;
class UAnimRuntimeTransformProviderData;

/**
 * People too far off to be anybody: no actor, no capsule, no mind, only a figure drawn many times that walks along the streets and round
 * their corners, or stands with others. -FarCrowd=<how many>, 300 without it, 0 for none; nothing else in the game knows of them. (-FarCrowdFrom=<m>: nobody of
 * them nearer to the eye than this.) All figures have the same bones in the same order. They
 * fall into a few builds: each walk is posed once for a build, and its figures take over the movement of the bones, which leaves everybody
 * their own size. (A joint that lies a few centimetres elsewhere is no more than a pixel from 35 m on.) What the engine offers and what
 * comes from whom: STATE_OF_THE_ART.md, "Crowds".
 */
class FSpaceFarCrowd
{
public:
	/** How many there may be: 300, or what -FarCrowd says. */
	static int32 Asked();
	~FSpaceFarCrowd();
	struct FWay { FVector From, To; double Half = 300.; }; // half: how far from the middle one can walk, cm
	/** Puts them along these ways, and moves them from then on. False if the material or the figures are not in this package (said in the log). */
	bool Begin(UWorld& World, const FVector& Up, const TArray<FWay>& Ways, int32 Many, const FString& Region = FString());
	/** Where people stand about in company: before stalls, by benches, at corners. Nowhere else. To be set before Begin. */
	TArray<FVector> Spots;
	/** The part of them who are out at this hour. The others go home where nobody sees it, and come back so. */
	void Out(double Part) { Wanted = FMath::RoundToInt32(FMath::Clamp(Part, 0., 1.)*People.Num()); }

	/** Whoever comes near becomes one of the town's own people, and goes back to being a figure far down the street: the same clothes, the same place, the
	 * same step, one for the other between two frames. What the town does for it: */
	struct FBody { FVector At = FVector::ZeroVector, Facing = FVector::ForwardVector; double Speed = 0., Split = 0.; bool bDressed = false, bFree = false; }; // split: how far the left foot is ahead of the right, cm
	struct FTown
	{
		TFunction<AActor*(const TCHAR* Role, uint32 Seed, const FVector& At, const FVector& Ahead, double Speed, bool bStands)> Call; // there, but not to be seen yet
		TFunction<void(AActor& A, AActor& B)> Talk, Walk; // walk: side by side, A leads
		TFunction<FBody(AActor& Who)> See;
		TFunction<void(AActor& Who)> Show;
		TFunction<void(AActor& Who, double Speed, double Seconds)> Pace;
		TFunction<void(AActor& Who, const FVector& By)> Nudge; // while nobody sees them: over a little, as they walk
		TFunction<bool(AActor& Who)> LetGo; // taken away; false: not now
		TFunction<bool(const FVector& At)> Unseen;
		TFunction<bool(const FVector& At, bool bWall)> Hidden; // the same for somebody close by: behind one's back or behind a wall; bWall: only behind a wall
	};
	FTown Town;
	/** Now and then: calls whoever has come near enough. */
	void Call();
	int32 Num() const { return People.Num(); }
	/** Where one looks from. */
	void SeenFrom(const FVector& InEye) { bCut |= Eye.IsSet() && FVector::DistSquared(Eye.GetValue(), InEye) > 1200.*1200.; Eye = InEye; }

private:
	static constexpr int32 Phases = 3;
	struct FClip { TStrongObjectPtr<const UAnimSequence> Loop; double Length = 1., Speed = 0.; int32 Kind = INDEX_NONE; }; // speed: cm/s this loop was walked at; 0: they stand
	struct FFigure
	{
		TWeakObjectPtr<UInstancedSkinnedMeshComponent> Body;
		TWeakObjectPtr<UAnimRuntimeTransformProviderData> Poses;
		TArray<int32> Tracks; // by clip and phase; none until somebody walks so
		int32 Build = 0;
	};
	struct FBuild
	{
		TWeakObjectPtr<const USkinnedAsset> Model;
		TArray<FVector> Joints; // at rest
		TBitArray<> Used; // by clip and phase
		TArray<TArray<FMatrix3x4>> Moved; // the finished bones, by clip and phase
	};
	/** The build this figure is close enough to, or a new one. */
	int32 BuildOf(const USkinnedAsset& Mesh);
	/** Side: how far to their right of the middle they keep, as a part of the half width. */
	struct FPerson
	{
		int32 Figure = 0, Clip = 0, Phase = 0, Way = 0; int32 Id = INDEX_NONE; double Side = 0.; bool bBack = false, bStands = false, bShown = true, bSettled = false; FVector At, Ahead; FTransform Was;
		const TCHAR* Role = TEXT(""); uint32 Seed = 0; double Tall = 1.; int32 With = INDEX_NONE; // with: whoever they stand talking to
		int32 Lead = INDEX_NONE; FVector2D Beside = FVector2D::ZeroVector; double Give = 0., Slow = 1.; // slow: behind somebody at their own pace, not on their heels; lead: whom they walk with, this far to the right and behind; give: over to the right, round somebody
		FVector Home = FVector::ZeroVector, HomeAhead = FVector::ForwardVector; bool bHome = false; // where they stood at first
		int32 Line = INDEX_NONE, Hat = 0; uint32 HatDye = 0; FVector Drill = FVector::ZeroVector, Second = FVector::ZeroVector; // what they wear, to tell them apart
		double NotBefore = 0., TurnedAt = -100.; int32 Tries = 0; // turnedAt: when they last turned back before somebody's nose
		TWeakObjectPtr<AActor> Near; bool bCalled = false, bLent = false, bLost = false; double Since = 0., Split = 0.; // called: somebody is there for them; lent: and is the one who is seen
	};
	/** The walk of theirs that a seed asks for. */
	int32 ClipOf(uint32 Seed) const;
	/** One of them against the one who is there for them. True: this one is not to be moved any further here. */
	bool Swap(FPerson& Person, double Seconds);
	void Anew(FPerson& Person);
	/** What stands on the ways: planters, stalls, pillars. Across each strip of a way, which lanes are shut; looked at once, when somebody first comes there. */
	struct FStrip { uint32 Shut = 0; bool bKnown = false; };
	TArray<TArray<FStrip>> Strips;
	int32 Looks = 0; // how many strips may still be looked at in this frame
	/** The nearest place to this one, across the way, where nothing stands. */
	FVector Clear(int32 Way, const FVector& At);
	/** Round whoever is in their way. */
	void GiveWay(int32 Index);
	/** For the log: one of them has become a person near by, or the other way about. */
	void Say(const TCHAR* What, const FPerson& Person, double GapCm, double Step, double Turned) const;
	int32 Wanted = 0, Kept = 0; double Kmost = 0.; // kept: how often the time was up and they stayed the figure they were
	bool InStep(int32 Track, const FBody& Body, double Was) const;
	TArray<double> Split, SplitWas; // of the feet, by clip and phase
	int32 Over = 0, Back = 0, Odd = 0; double OverCm = 0.;
	struct FEnd { int32 Way = 0; bool bBack = false; }; // a way that begins here, and whether it is walked from its far end
	/** The bones against their parents, in the proportions of the first build. */
	void Read(const FClip& Clip, double At, TArray<FTransform>& Out) const;
	void Pose();
	void Tick(double Seconds);
	FVector From(const FEnd& End) const { return End.bBack ? Ways[End.Way].To : Ways[End.Way].From; }
	FVector To(const FEnd& End) const { return End.bBack ? Ways[End.Way].From : Ways[End.Way].To; }
	FTransform Stand(const FPerson& Person) const;
	/** One step on: always the way they face, so the feet hold; round the corners in a bow. */
	void Step(FPerson& Person, double Seconds);

	TWeakObjectPtr<AActor> Holder;
	TArray<FClip> Clips;
	TArray<FFigure> Figures;
	TArray<FBuild> Builds;
	TArray<FPerson> People;
	TArray<FWay> Ways;
	TArray<TArray<FEnd>> On; // by way and end of it (2*way, +1 for walked back): where one can go on from there
	FRandomStream Chance{9176};
	TOptional<FVector> Eye;
	/** Seconds until one is within 15 m of somebody, by how fast one comes nearer; much, if one does not. */
	double Until(const FVector& At) const;
	/** The player runs or flies. */
	bool Rushes() const;
	TOptional<FVector> EyeWas;
	FVector EyeGoes = FVector::ZeroVector; // cm a second
	int32 Hurried = 0;
	/** As many are near as may be, so those one has run past make room for those ahead. */
	bool bFull = false;
	int32 Passed = 0;
	bool bCut = false; // one looks from somewhere else altogether since the last frame
	int32 Turned = 0, Cleared = 0;
	double PlainFor = 0., Nearest = 1.e6; // how long figures were to be seen nearer than 15 m, in seconds of a person, and the nearest of them, cm
	/** A figure is only for looking at from afar: whoever has not become somebody by then turns round well before one could see their painted face. */
	void KeepOff(double Step_);
	int32 Walks = 0; // the first so many clips are walked
	FVector Up = FVector::UpVector;
	FDelegateHandle Ticking;
	TArray<TArray<FTransform>> Locals; // by clip and phase
	double Now = 0., SaidAt = 0., Spent = 0.;
	int32 Ticks = 0;
};
