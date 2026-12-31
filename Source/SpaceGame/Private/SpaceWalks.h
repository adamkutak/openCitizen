#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
struct FCompactPose;
class USkeletalMeshComponent;

/** How people walk: nine in ten of our residents went by the same three captured loops, all at the same pace, like a parade. Everybody has a manner of
 * their own now, by their seed, and a pace near the one it was captured at: a loop played a third too slow looks as if they waded. The new manners are
 * from "The 100STYLE Dataset - Ian Mason" (Ian Mason, Sebastian Starke, Taku Komura, CC BY 4.0), fitted to our skeleton with Tools/qa/body/walks.py.
 * They stand in the same manner, so hands that are in the pockets stay there when somebody stops. Opt-in for now: -Walks. (-PriorWalks: never;
 * -PriorStands: they walk so, but all stand alike.) */
namespace SpaceWalks
{
	struct FKind
	{
		const TCHAR* Clip; // none: one of the two walks everybody had
		int32 Share;       // of a hundred people
		double From, To;   // how fast people go who walk so, cm/s
		bool bLong;        // of those two, the one with the long step
		bool bArms;        // the arms do something of their own: only with nothing in the hands and nothing else to do
		bool bOnBody;      // they lie on the body on purpose
		const TCHAR* Stand; // how they stand when they have nothing to do; none: as everybody did
		double Most = 1.;   // how much of the clip shows, the rest is the ordinary walk: a performer who acts tired is bent double by it
		double Low = 14.;   // how far the head has to come up in the clip itself, degrees: LiftOf (tired: half of it shows, the face 8 degrees below level then)
	};
	enum EKind : int32 { Relaxed, Brisk, Plain, Proud, Tired, Pockets, Folded, BehindBack, CallLeft, CallRight, Count };
	const FKind& Kind(int32 I);

	bool On();
	/** Which one is theirs; INDEX_NONE without -Walks. */
	int32 Of(uint32 Seed);
	/** The same, unless somebody close by walks so already: two of a kind side by side are the parade again. Ids are those of the people; seconds of the world. */
	int32 Choose(uint32 Id, uint32 Seed, const FVector& AtCm, double Now);
	/** The legs of a walk whose arms are asked for elsewhere: not back to the ordinary one, only to one whose arms are free. */
	int32 WithHandsFull(int32 Kind);
	void Here(uint32 Id, const FVector& AtCm, double Now);
	/** The next seed from this one whose owner walks so (with or without -Walks: the same people for both films). */
	uint32 SeedOf(int32 Kind, uint32 From);
	const UAnimSequence* Clip(int32 Kind);
	const UAnimSequence* StandClip(int32 Kind);
	/** How far neck and head have to come up in one of these clips, rad; 0 for any other. The performer's markers were zeroed with the head tipped, so on our skeleton all of
	 * them looked at the ground 5 m ahead, on the phone and proud alike, and by turns. Any thread. (-PriorNape) */
	float LiftOf(const UAnimSequence* Clip);
	/** How far their back has to come forward, rad (down); 0 for any other. The performer's skeleton has an upright back at rest and ours leans behind its hips there, which was
	 * lost in the transfer: the plain walk leant 1.9 degrees back and the engine's own leans 2.1 forward. Not where a hand rests on the hips or in a pocket, nor for the tired,
	 * who are bent as it is. Any thread. (-PriorWalksUpright: as they were captured, the hips ahead and the chest hanging back.) */
	float LeanOf(const UAnimSequence* Clip);
	/** The same lift on a clip's own pose, for whoever plays it without our anim instance (SpaceFarCrowd.cpp): from the foot of the neck .57 of it, the rest half-way up, as LiftHead does. */
	void Lift(FCompactPose& Pose, const UAnimSequence* Clip);
	/** What a step of theirs is of a step in the clips. A clip turns joints, so on shorter legs it goes less far; with one distance for everybody the feet were
	 * pulled 70 cm apart on legs of 75 cm as on legs of 92, and short people lunged along. 1 with -PriorLegStride. */
	double StepShare(const USkeletalMeshComponent* Body);
	/** Their legs against those the clips were fitted to. */
	double LegShare(const USkeletalMeshComponent* Body);
	/** How much faster or slower than they are told they go: a calm walk only, and nobody who is with somebody. Tall: against a person of ordinary height. */
	double Pace(uint32 Seed, double Speed, double Tall, bool bLaden, bool bCalmAndAlone, double Urge = 1.); // (Urge: what they are about)
}
