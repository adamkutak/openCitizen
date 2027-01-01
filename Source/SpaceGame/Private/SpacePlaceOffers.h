#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceSmartObjectRegistry.h"

/**
 * What a place for people offers the player. They are all in one list: seats, but also where one stands at a counter, a shrine or a cart.
 * Only sitting down is something the player does there; offered the others ("Browse Kiosk", at a shrine) they just stood still.
 */
namespace SpacePlaceOffers
{
	inline bool Prior() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorOffers")); return bPrior; }

	/** Where using it does something. (On a bunk the player sits.) */
	inline constexpr uint32 Seats = ESpaceSmartSlotKind::SitAny | ESpaceSmartSlotKind::LieBunkSleep;

	inline uint32 Mask() { return Prior() ? ESpaceSmartSlotKind::All & ~ESpaceSmartSlotKind::CoverAny : Seats; }

	/** Kind: what the place is for, in the new quarters; every seat there is entered in the list as a bench. */
	inline const TCHAR* Words(const uint32 Is, const FString* Kind)
	{
		if ((Is & Seats) == 0u) // (only with -PriorOffers)
		{
			if ((Is & ESpaceSmartSlotKind::StandWorkbenchRepair) != 0u) { return TEXT("Use Workbench"); }
			if ((Is & ESpaceSmartSlotKind::StandConsoleOperate) != 0u)  { return TEXT("Operate Console"); }
			if ((Is & ESpaceSmartSlotKind::StandVendorCounter) != 0u)   { return TEXT("Step Up to Counter"); }
			if ((Is & ESpaceSmartSlotKind::StandButtonPress) != 0u)     { return TEXT("Press Intercom"); }
			if ((Is & ESpaceSmartSlotKind::StandCratePickupDrop) != 0u) { return TEXT("Handle Cargo Crate"); }
			return TEXT("Browse Kiosk");
		}
		if (Kind && !Prior())
		{
			if (*Kind == TEXT("bench") || *Kind == TEXT("waiting") || *Kind == TEXT("garden")) { return TEXT("Sit on Bench"); }
			return *Kind == TEXT("coffee") || *Kind == TEXT("supper") ? TEXT("Sit at Table") : TEXT("Sit Down");
		}
		if ((Is & ESpaceSmartSlotKind::SitDinerBooth) != 0u)       { return TEXT("Sit in Booth"); }
		if ((Is & ESpaceSmartSlotKind::SitBarStoolHigh) != 0u)     { return TEXT("Sit on Bar Stool"); }
		if ((Is & ESpaceSmartSlotKind::SitPlazaBench) != 0u)       { return TEXT("Sit on Bench"); }
		if ((Is & ESpaceSmartSlotKind::SitTransitBench) != 0u)     { return TEXT("Sit on Bench"); }
		if ((Is & ESpaceSmartSlotKind::SitFloorCushion) != 0u)     { return TEXT("Sit on Cushion"); }
		if ((Is & ESpaceSmartSlotKind::SitOfficeChair) != 0u)      { return TEXT("Sit in Chair"); }
		if ((Is & ESpaceSmartSlotKind::LieBunkSleep) != 0u)        { return TEXT("Sit on Bunk"); }
		if ((Is & ESpaceSmartSlotKind::SitPilotHelm) != 0u)        { return TEXT("Sit at Helm"); }
		if ((Is & ESpaceSmartSlotKind::SitEngineeringChair) != 0u) { return TEXT("Sit at Engineering"); }
		return TEXT("Sit Down"); // sofas and armchairs
	}
}
