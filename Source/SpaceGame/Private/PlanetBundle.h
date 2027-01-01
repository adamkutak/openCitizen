#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

namespace PlanetUnreal
{
	// The work on loading and far land, judged together on one long flight. When its film is clean this one line makes it the usual way.
	constexpr bool bBundleIsUsual = true;

	// One part of it: asked for by name or with -LoadingBundle; kept off by -Prior<Name>, or all of it by -PriorLoading.
	inline bool Bundled(const TCHAR* Name)
	{
		const TCHAR* Line = FCommandLine::Get();
		if (FParse::Param(Line, *(FString(TEXT("Prior")) + Name)) || FParse::Param(Line, TEXT("PriorLoading"))) { return false; }
		return bBundleIsUsual || FParse::Param(Line, TEXT("LoadingBundle")) || FParse::Param(Line, Name);
	}

	// Are the materials here that the woods round the settlements and the cure of the white crowns were made for? They are assets and travel apart from the code: a build with the older ones
	// would show those woods wrong. Asked for by a number that only the new ones have. (The older bark also takes every bit from 4 on for snow at its foot.) On the game's thread; answered once.
	inline bool NewWoodMaterials()
	{
		static const bool bHere = []
		{
			const TCHAR* const Asked[][2] = {{TEXT("/Game/Planet/M_PlanetGround_Country"), TEXT("ClosedWoods")}, {TEXT("/Game/Planet/Wild/M_WildLeaf"), TEXT("Needles")}, {TEXT("/Game/Planet/Wild/M_WildBark"), TEXT("Needles")}};
			FString Older;
			for (const auto& One : Asked)
			{
				float Any = 0.f;
				const UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, One[0]);
				if (!Material || !Material->GetScalarParameterValue(FMaterialParameterInfo(One[1]), Any)) { Older += FString(TEXT(" ")) + FPackageName::GetShortName(One[0]) + (Material ? TEXT("") : TEXT(" (missing)")); }
			}
			if (Older.IsEmpty()) { UE_LOG(LogTemp, Display, TEXT("[woods] new wood materials: all three are here")); }
			else { UE_LOG(LogTemp, Error, TEXT("[woods] OLDER MATERIALS:%s. New woods round settlements, painted ages and the cure of white crowns are OFF"), *Older); }
			return Older.IsEmpty();
		}();
		return bHere;
	}
}
