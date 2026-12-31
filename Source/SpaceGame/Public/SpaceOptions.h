#pragma once

#include "CoreMinimal.h"

/** Picture and input preferences shared by the pause menu and scripted views. */
struct SPACEGAME_API FSpaceOptions
{
	static constexpr int32 Epic = 3;
	int32 Detail = Epic;      // Unreal GI, reflection and shadow scalability groups
	int32 RenderScale = 100;   // Native resolution unless the player chose an explicit scale.
	double LookSpeed = 1.0;   // times the ordinary turn for a move of the mouse
	bool bInvertLook = false; // mouse forward looks down
	int32 View = 75;          // degrees across, on foot
	bool bReduceFlashing = false; // lightning only as a slow glow, with no flicker and no bolt

	static FSpaceOptions& Get();
	static FString LightingName(int32 Level);

	void Load();
	void Save() const;
	/** Sets the engine to suit. */
	void Apply() const;

	/** A move of the mouse up or down, as the player wants it read. */
	double Pitch(const double Raw) const { return bInvertLook ? -Raw : Raw; }
};
