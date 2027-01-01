#pragma once

#include "CoreMinimal.h"

class UStaticMeshComponent;

/** The little display on the back of the rifle's sight and of the pistol: how many are left, as it stands now. The models have "30" and "12" cut into them for good. */
namespace SpaceGunCounter
{
	void Show(UStaticMeshComponent* Rifle, int32 Rounds, int32 Full, bool bPistol = false);
}
