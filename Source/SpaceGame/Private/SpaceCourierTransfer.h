#pragma once

#include "CoreMinimal.h"
#include "SpaceCharacter.h"
#include "SpaceCourierMotion.h"

struct FSpaceCourierRack;

struct FSpaceCourierTransfer
{
	using EStep = wyvern::courier::Task;
	using FMove = wyvern::courier::Motion;
	static void Begin(ASpaceCharacter& By);
	static void Finish(ASpaceCharacter& By,bool bRestore);
	static void Input(ASpaceCharacter& By,ASpaceCharacter::FCommands& Keys,double Dt,const FVector& Up);
	static void Animate(ASpaceCharacter& By,double Dt);
	static void Use(ASpaceCharacter& By,bool bPush);
	static void SyncPose(const ASpaceCharacter& By,USpaceAnimInstance& Anim);
	EStep Step() const { return Task; }
	double Elapsed() const { return Clock; }
	const FMove& Motion() const { return Pose; }
	double EyeGapCm=0.; // the most the view has been from the bearer's own eyes so far
	FString Prompt(const ASpaceCharacter& By) const;

private:
	EStep Task=EStep::Approach;
	EStep Destination=EStep::Lift;
	FMove Pose;
	TWeakPtr<FSpaceCourierRack> Shelf;
	TWeakObjectPtr<ASpaceShip> Support;
	FTransform Fixed;
	double Clock=0.;
	double Stride=0.;
	double FloorBend=1.;
	bool bMoving=false;
	bool bReleased=false;
	bool bQueuedUse=false;
	bool bBackOfCase=false;

	void Start(EStep What);
	void Remember(const ASpaceCharacter& By,const FTransform& World);
	FTransform Rest() const;
	bool DropPoint(ASpaceCharacter& By);
	static TSharedPtr<FSpaceCourierRack> Find(const ASpaceCharacter& By);
};
