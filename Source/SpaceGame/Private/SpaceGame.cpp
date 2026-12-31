#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "SpaceBodyList.h"

namespace
{
	/** The land as it is meant to be seen. A plain start gets all of it; the code asks for each part by its switch, so what is not
	 *  on the start line is put there once, before any world is made. -No<Name> leaves out one part, -PriorLook the whole set. */
	void AddTheLandsLook()
	{
		if (!FCommandLine::IsInitialized() || FParse::Param(FCommandLine::Get(), TEXT("PriorLook"))) { return; }
		static const TCHAR* const Parts[] = {TEXT("ArdenGround"), TEXT("StrataLOD"), TEXT("StrataCliffs"), TEXT("BiomeShaders"), TEXT("WholeView"), TEXT("RockSkin"),
			TEXT("GreatDunes"), TEXT("StoneHerds"), TEXT("RockWalls")}; // (RockWalls: on Kharis; Tools/planet_lab/more/rock_teeth.cpp watches it for teeth)
		for (const TCHAR* Part : Parts)
		{
			if (FParse::Param(FCommandLine::Get(), Part) || FParse::Param(FCommandLine::Get(), *(FString(TEXT("No")) + Part))) { continue; }
			FCommandLine::Append(*(FString(TEXT(" -")) + Part));
		}
		static const TPair<const TCHAR*, const TCHAR*> Amounts[] = {{TEXT("ArdenGrassLOD="), TEXT("1")}, {TEXT("FullGrassM="), TEXT("158")}};
		for (const TPair<const TCHAR*, const TCHAR*>& Amount : Amounts)
		{
			FString Given;
			if (!FParse::Value(FCommandLine::Get(), Amount.Key, Given)) { FCommandLine::Append(*(FString(TEXT(" -")) + Amount.Key + Amount.Value)); }
		}
		UE_LOG(LogTemp, Display, TEXT("[land-look] on (-PriorLook: off)"));
	}

	class FSpaceGameModule final : public FDefaultGameModuleImpl
	{
		virtual void StartupModule() override
		{
			FDefaultGameModuleImpl::StartupModule();
			AddTheLandsLook();
			SpaceBodyList::Begin();
		}
	};
}

IMPLEMENT_PRIMARY_GAME_MODULE(FSpaceGameModule, SpaceGame, "SpaceGame");
