#pragma once

#include "CoreMinimal.h"

class APlanetActor;

namespace planet { struct Vec3d; }

/**
 * What a flash in the clouds does down here: the stroke to the ground, its light on the land and the thunder that follows.
 * The glow inside the cloud itself is drawn by the cloud material (SpaceCloudscape::Live).
 */
namespace SpaceStorm
{
	struct FFlash
	{
		float Power = 1.f;     // 1 a full stroke
		float Lasts = .4f;
		float Beat = 20.f;     // radians per second between the strokes that follow each other down the same channel
		double BaseM = 1500.;  // of the cloud, over the planet's radius
		uint32 Seed = 1;
		bool bGround = false;
	};
	/** Flashes are held to what is safe to look at (SpaceFlashLimit.h). -PriorLightning, for comparison only: the hard flicker of before. */
	bool Limited();
	/** The player's "Reduce flashing" (FSpaceOptions), or -ReduceFlashing. */
	bool Slow();
	/** How bright it is at this age, 0..1; the same for the cloud, the channel and the land. */
	float Light(const FFlash& Flash, float Age);
	void Begin(const APlanetActor& World, const FVector& ViewCm, const planet::Vec3d& At, const FFlash& Flash, double SunDotUp);
	/** Every frame. Under a roof or in a cabin the thunder is duller and softer. */
	void Tick(UWorld& World, const FVector& ViewCm, double Seconds, bool bIndoors);
}
