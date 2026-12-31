// The check of the game's own systems, run by `python3 Tools/ue.py systems`: items and
// inventories, the ship's machinery, the factions and their people, mending an engine by hand,
// and a picture of every panel of the menu.

#include "SpaceGameMode.h"

#include "SpaceOptions.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "SpaceCharacter.h"
#include "SpaceShip.h"
#include "SpaceSite.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpaceSystems, Display, All);

void ASpaceGameMode::TickSystemsTest(const float DeltaSeconds)
{
	if (!Walker || !Ship || (TestPhase == 0 && !StandingReady(DeltaSeconds, TEXT("systems"))))
	{
		return;
	}
	TestClock += DeltaSeconds;
	const double T = TestClock;
	const auto Next = [this]()
	{
		++TestPhase;
		TestClock = 0.0;
		TestLogAt = 0.0;
		TestPictures = 0;
		TestNote = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		TestFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceSystems, Display, TEXT("[systems] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	// A picture of the screen as it is, menu and all; each waits for the one before.
	const auto Picture = [this](const TCHAR* Name)
	{
		const FString File = ShotDir / FString::Printf(TEXT("systems_%s.png"), Name);
		IFileManager::Get().Delete(*File, false, true, true);
		FScreenshotRequest::RequestScreenshot(File, true, false);
	};
	// One step of a list of things to show: at its time, do it; a little later, take its picture.
	int32 Step = 0;
	const auto Show = [&](const TCHAR* Name, const TFunctionRef<void()> Do)
	{
		const double At = 0.4 + 1.5 * Step;
		if (TestNote == Step * 2 && T >= At)
		{
			Do();
			++TestNote;
		}
		else if (TestNote == Step * 2 + 1 && T >= At + 1.1)
		{
			Picture(Name);
			++TestNote;
		}
		++Step;
	};
	FSpaceShipSystems& Machinery = Ship->Machinery();

	if (TestPhase == 0)
	{
		// --- items and inventories.
		Check(SpaceItems::Num() > 100 && SpaceItems::Find(TEXT("multitool")) >= 0, FString::Printf(TEXT("%d kinds of item in the catalogue"), SpaceItems::Num()));
		FSpaceInventory Bag;
		Bag.CapacityKg = 10.0;
		const int32 Rifle = SpaceItems::Find(TEXT("rifle"));
		Check(Bag.Add(Rifle, 5) == 2 && Bag.Count(Rifle) == 2, TEXT("a ten kilo bag takes two rifles of five offered"));
		Check(Bag.Add(TEXT("stim"), 12) == 12 && Bag.Num() == 4, FString::Printf(TEXT("twelve stims lie in two stacks: %d stacks in the bag"), Bag.Num()));
		FSpaceInventory Other;
		Other.CapacityKg = 100.0;
		Check(FSpaceInventory::Move(Bag, Other, Bag.StackOf(Rifle), 1) == 1 && Other.Count(Rifle) == 1 && Bag.Count(Rifle) == 1, TEXT("a rifle passes from one inventory to another"));
		FSpaceInventory Read;
		Read.Load(Bag.Save());
		Check(Read.Count(Rifle) == 1 && Read.Count(TEXT("stim")) == 12, TEXT("an inventory reads back as it was kept"));
		Check(PlayerPack.Count(TEXT("pistol")) == 1 && PlayerPack.Count(TEXT("multitool")) == 1 && Walker->Carries(ESpaceItem::Rifle) >= 0,
			FString::Printf(TEXT("the pilot starts with a pack: %d kinds of thing, %s"), PlayerPack.Num(), *SpaceItems::MassText(PlayerPack.MassKg())));

		// --- the ship's machinery.
		Check(Machinery.Bays().Num() >= 13 && Machinery.BayOf(ESpaceBay::Gun, FMath::Max(Ship->Class().Muzzles.Num(), 1) - 1) >= 0 && Machinery.Conduits().Num() > 10, FString::Printf(TEXT("the Wyvern has %d bays and %d lines"), Machinery.Bays().Num(), Machinery.Conduits().Num()));
		Check(FMath::IsNearlyEqual(Machinery.PowerShare(), 1.0, 0.001) && FMath::IsNearlyEqual(Ship->EnginePower(), 1.0, 0.01),
			FString::Printf(TEXT("as built, the plant feeds everything (%.0f%%) and the engines give %.0f%%"), Machinery.PowerShare() * 100.0, Ship->EnginePower() * 100.0));
		const int32 PortEngine = Machinery.BayOf(ESpaceBay::Engine, 0);
		Machinery.Bays()[PortEngine].Health = 0.0f;
		Machinery.Tick(0.0, FSpaceShipSystems::FLoad());
		Check(Ship->EnginePower() < 0.7, FString::Printf(TEXT("with the port engine dead the ship has %.0f%% of its thrust"), Ship->EnginePower() * 100.0));
		Machinery.Bays()[PortEngine].Health = 1.f;
		const int32 Plant = Machinery.BayOf(ESpaceBay::PowerPlant);
		Machinery.Bays()[Plant].Health = 0.3f;
		Machinery.Tick(0.0, FSpaceShipSystems::FLoad());
		const double Starved = Machinery.PowerShare();
		const int32 ShieldBay = Machinery.BayOf(ESpaceBay::Shield);
		Machinery.Bays()[ShieldBay].bOn = false;
		Machinery.Tick(0.0, FSpaceShipSystems::FLoad());
		Check(Starved < 0.7 && Machinery.PowerShare() > Starved + 0.1, FString::Printf(TEXT("a hurt plant gives %.0f%% of what is asked; with the shields switched off, %.0f%%"), Starved * 100.0, Machinery.PowerShare() * 100.0));
		Machinery.Bays()[ShieldBay].bOn = true;
		Machinery.Bays()[Plant].Health = 1.f;
		// Hits that get through find things.
		int32 Found = 0;
		for (int32 Hit = 0; Hit < 60; ++Hit)
		{
			Found += Machinery.Hit(9.0, FVector(-0.3, -5.6, 1.8)).IsEmpty() ? 0 : 1;
		}
		Check(Machinery.Faults().Num() > 0 && Machinery.WorstHealth() < 0.9f,
			FString::Printf(TEXT("sixty hits by the port engine left %d faults (worst %.0f%%), %d of them called out"), Machinery.Faults().Num(), Machinery.WorstHealth() * 100.f, Found));
		const int32 Bill = Machinery.RepairBill();
		Machinery.RepairAll(false);
		Check(Bill > 0 && Machinery.Faults().IsEmpty(), FString::Printf(TEXT("a yard would mend it all for %d cr, and it is then sound"), Bill));
		// A better shield generator, bought and fitted.
		const double Before = Ship->ShieldPoints();
		Economy.Pay(60000);
		Factions.Adjust(ESpaceFaction::Freeholders, 60.0, TEXT("for the check"));
		const TArray<int32> Shields = SpaceItems::ForBay(ESpaceBay::Shield, 1);
		const int32 Had = Economy.Credits();
		Check(Shields.Num() == 3 && FitComponent(FSpaceSystem::Outpost, ShieldBay, Shields[2], true) && Ship->ShieldPoints() > Before * 2.0 && Economy.Credits() < Had,
			FString::Printf(TEXT("the best shield generator fitted for %d cr: shields %.0f points, from %.0f"), Had - Economy.Credits(), Ship->ShieldPoints(), Before));
		FSpaceShipSystems Copy;
		Copy.Load(Machinery.Save());
		Check(Copy.Bays().Num() == Machinery.Bays().Num() && Copy.Bays()[ShieldBay].Item == Shields[2], TEXT("the machinery reads back as it was kept"));

		// --- the factions.
		const int32 Concord = Factions.Standing(ESpaceFaction::Concord);
		const int32 Kites = Factions.Standing(ESpaceFaction::Kites);
		Factions.Adjust(ESpaceFaction::Kites, -20.0, TEXT("for the check"));
		Check(Factions.Standing(ESpaceFaction::Kites) == Kites - 20 && Factions.Standing(ESpaceFaction::Concord) > Concord,
			FString::Printf(TEXT("hurting the Kites pleases the Concord: %+d to %+d"), Concord, Factions.Standing(ESpaceFaction::Concord)));
		Check(Factions.Tier(ESpaceFaction::Freeholders) >= ESpaceStanding::Trusted && Factions.GradeSold(ESpaceFaction::Freeholders) == 3 && Factions.BuyFactor(ESpaceFaction::Freeholders) < 1.0,
			FString::Printf(TEXT("the Freeholders hold the pilot %s: their best goods, at x%.2f"), FSpaceFactions::StandingName(Factions.Tier(ESpaceFaction::Freeholders)), Factions.BuyFactor(ESpaceFaction::Freeholders)));
		Check(!Factions.Serves(ESpaceFaction::Kites) && Factions.AttacksOnSight(ESpaceFaction::Kites), TEXT("the Kites will not deal, and shoot on sight"));
		{
			// No counter may buy a tonne back for more than it asks, however much its owners like the pilot; and nobody shares a name.
			int32 Counters = 0, Gains = 0, Doubles = 0;
			for (int32 Place = 0; Place < System.Num(); ++Place)
			{
				for (int32 Good = 0; Good < static_cast<int32>(ESpaceGood::Count); ++Good)
				{
					const int32 Asks = Economy.BuyPrice(Place, static_cast<ESpaceGood>(Good));
					Counters += Asks > 0 ? 1 : 0;
					Gains += Asks > 0 && Economy.SellPrice(Place, static_cast<ESpaceGood>(Good)) >= Asks ? 1 : 0;
				}
			}
			TSet<FString> Names;
			for (const FSpacePerson& Each : Factions.People()) { bool bHad = false; Names.Add(Each.Name, &bHad); Doubles += bHad ? 1 : 0; }
			Check(Counters > 0 && Gains == 0, FString::Printf(TEXT("%d counters, %d of them pay more than they ask"), Counters, Gains));
			Check(Doubles == 0, FString::Printf(TEXT("%d people, %d with somebody else's name"), Factions.People().Num(), Doubles));
		}
		Check(Factions.CannotJoin(ESpaceFaction::Concord).Len() > 0 && Factions.Join(ESpaceFaction::Freeholders) && Factions.Rank() == 1,
			FString::Printf(TEXT("the Concord will not have the pilot yet; the Freeholders take them as %s"), *Factions.Title()));
		Factions.Adjust(ESpaceFaction::Freeholders, 20.0, TEXT("work done"));
		Check(Factions.Rank() >= 2 && Factions.Stipend() > 0, FString::Printf(TEXT("merit %d: now %s, with a stipend of %d cr a day"), Factions.Merit(), *Factions.Title(), Factions.Stipend()));

		// --- people.
		int32 Here = 0;
		int32 Armed = 0;
		for (const FSpacePerson& Each : Factions.People())
		{
			Here += Each.Place == FSpaceSystem::Outpost ? 1 : 0;
			Armed += Each.Pack.Best(ESpaceItemKind::Weapon) >= 0 ? 1 : 0;
		}
		const FSpacePerson* Leader = Factions.Leader(FSpaceSystem::Outpost);
		Check(Here >= 12 && Leader != nullptr, FString::Printf(TEXT("%d people at Fallow, led by %s"), Here, Leader ? *FString::Printf(TEXT("%s, %s"), *Leader->Name, *Factions.RankName(*Leader)) : TEXT("nobody")));
		const FSpacePerson* Hand = nullptr;
		for (const FSpacePerson& Each : Factions.People())
		{
			if (Each.Place == FSpaceSystem::Outpost && Each.Role == TEXT("worker"))
			{
				Hand = &Each;
				break;
			}
		}
		const TArray<const FSpacePerson*> Above = Hand ? Factions.Superiors(Hand->Id) : TArray<const FSpacePerson*>();
		Check(Above.Num() >= 2 && Above.Last() == Leader, FString::Printf(TEXT("a hand answers up a chain of %d to the %s"), Above.Num(), Leader ? *Factions.RankName(*Leader) : TEXT("?")));
		Check(Armed >= 4, FString::Printf(TEXT("%d people carry a weapon of their own"), Armed));
		FSpaceFactions Kept;
		Kept.Load(Factions.Save());
		Check(Kept.Standing(ESpaceFaction::Kites) == Factions.Standing(ESpaceFaction::Kites) && Kept.Member() == ESpaceFaction::Freeholders && Kept.Leader(FSpaceSystem::Outpost) != nullptr,
			TEXT("the factions and their people read back as they were kept"));
		// Something for the plan to show: a few hurts.
		Machinery.Bays()[PortEngine].Health = 0.34f;
		Machinery.Bays()[Machinery.BayOf(ESpaceBay::Cooler)].Health = 0.62f;
		Machinery.Bays()[FMath::Max3(Machinery.BayOf(ESpaceBay::Gun, 1), Machinery.BayOf(ESpaceBay::Gun, 0), 0)].Health = 0.02f; // (one gun or two)
		Machinery.Conduits()[2].Health = 0.1f;
		Machinery.Conduits()[5].Health = 0.6f;
		Machinery.Tick(0.0, FSpaceShipSystems::FLoad());
		Economy.Load(ESpaceGood::Produce, 4);
		Economy.Hold().Add(SpaceItems::ForBay(ESpaceBay::Utility, 1)[0], 1, 0.8f);
		Next();
	}
	else if (TestPhase == 1)
	{
		// --- a port's services, tab by tab.
		Show(TEXT("01_market"), [&]() { OpenServices(FSpaceSystem::Outpost, TEXT("trader")); MenuStack.Move(1); MenuStack.Move(1); });
		Show(TEXT("02_jobs"), [&]() { Check(MenuStack.Tab(TEXT("Jobs")), TEXT("the job board is a tab of the port's page")); });
		Show(TEXT("03_shipyard"), [&]() { MenuStack.Tab(TEXT("Shipyard")); Check(MenuStack.Find(TEXT("Port engine")), TEXT("the shipyard lists the port engine's bay")); });
		Show(TEXT("04_bay"), [&]() { MenuStack.Pick(); MenuStack.Move(1); });
		Show(TEXT("05_stores"), [&]() { MenuStack.Back(); MenuStack.Find(TEXT("Stores")); MenuStack.Pick(); MenuStack.Find(TEXT("Engineer")); });
		Show(TEXT("06_crew"), [&]() { MenuStack.Back(); MenuStack.Tab(TEXT("Crew")); });
		Show(TEXT("07_faction"), [&]() { MenuStack.Tab(TEXT("Freeholders")); MenuStack.Move(1); });
		if (TestNote >= Step * 2 && T >= 0.4 + 1.5 * Step)
		{
			MenuStack.Close();
			Next();
		}
	}
	else if (TestPhase == 2)
	{
		// --- the pilot's own books.
		Show(TEXT("08_ship"), [&]() { BooksTab = 0; OpenLedger(); MenuStack.Find(TEXT("Port engine")); });
		Show(TEXT("09_pack"), [&]() { MenuStack.Tab(TEXT("Pack")); MenuStack.Find(TEXT("Marrow")); });
		Show(TEXT("10_hold"), [&]() { MenuStack.Tab(TEXT("Hold")); });
		Show(TEXT("11_standing"), [&]() { MenuStack.Tab(TEXT("Standing")); MenuStack.Move(1); });
		// (The other tabs, for their looks.)
		Show(TEXT("11f_jobs"), [&]() { MenuStack.Tab(TEXT("Jobs")); });
		Show(TEXT("11g_crew"), [&]() { MenuStack.Tab(TEXT("Crew")); });
		Show(TEXT("11h_skills"), [&]() { MenuStack.Tab(TEXT("Skills")); });
		Show(TEXT("11i_contacts"), [&]() { MenuStack.Tab(TEXT("Contacts")); });
		Show(TEXT("11j_log"), [&]() { MenuStack.Tab(TEXT("Log")); });
		if (Sim.IsBuilt())
		{
			// (-LivingWorld) The world, two days on: its realms, places and traffic, and one realm's lords.
			Show(TEXT("11c_world"), [&]()
			{
				Sim.Tick(FSpaceEconomy::DaySeconds * 2.0, System, Economy, Factions);
				MenuStack.Tab(TEXT("World"));
				MenuStack.Find(TEXT("FALLOW")) || MenuStack.Find(TEXT("Fallow"));
			});
			Show(TEXT("11d_realm"), [&]() { MenuStack.Find(TEXT("Ringers")); MenuStack.Pick(); MenuStack.Find(TEXT("Guildmaster")); });
			Show(TEXT("11e_traffic"), [&]() { MenuStack.Back(); MenuStack.Find(TEXT("Free traders")); });
		}
		// (The Escape menu, opened here without stopping the clock this check runs by.)
		Show(TEXT("11b_paused"), [&]()
		{
			MenuStack.Close();
			MenuStack.Open([this](FSpaceMenuPage& Page) { PausePage(Page); });
			FSpaceOptions& Options = FSpaceOptions::Get();
			const int32 Start = Options.Detail;
			const int32 Scale = Options.RenderScale;
			MenuStack.Find(TEXT("Lighting"));
			for (int32 i = Start; i > 0; --i) { MenuStack.Left(); }
			const int32 Low = Options.Detail;
			bool bMatched = Low == 0;
			for (int32 i = 1; i <= FSpaceOptions::Epic; ++i)
			{
				MenuStack.Right();
				bMatched &= Options.Detail == i && Options.RenderScale == Scale;
			}
			for (int32 i = FSpaceOptions::Epic; i > Start; --i) { MenuStack.Left(); }
			Check(bMatched && Options.Detail == Start && Options.RenderScale == Scale,
				TEXT("the lighting slider uses Unreal's four levels and preserves picture size"));
			const bool bCalm = Options.bReduceFlashing;
			const bool bFound = MenuStack.Find(TEXT("Reduce flashing"));
			if (bFound) { MenuStack.Pick(); }
			Check(bFound && Options.bReduceFlashing != bCalm, TEXT("the Escape menu switches flashing light down"));
			Options.bReduceFlashing = bCalm;
		});
		Show(TEXT("11f_credits"), [&]()
		{
			Check(MenuStack.Find(TEXT("Credits")), TEXT("the Escape menu leads to the credits"));
			MenuStack.Pick();
			MenuStack.Find(TEXT("Ways of walking"));
		});
		Show(TEXT("11c_keys"), [&]() { MenuStack.Find(TEXT("The keys")); MenuStack.Pick(); });
		if (TestNote >= Step * 2 && T >= 0.4 + 1.5 * Step)
		{
			MenuStack.Close();
			Next();
		}
	}
	else if (TestPhase == 3)
	{
		// --- people: a word with whoever runs the place, and trading from a guard's own pack.
		const FSpacePerson* Leader = Factions.Leader(FSpaceSystem::Outpost);
		const FSpacePerson* Guard = nullptr;
		for (const FSpacePerson& Each : Factions.People())
		{
			if (Each.Place == FSpaceSystem::Outpost && Each.Role == TEXT("guard"))
			{
				Guard = &Each;
				break;
			}
		}
		Show(TEXT("12_talk"), [&]() { if (Leader) { OpenTalk(Leader->Id); } });
		Show(TEXT("12b_news"), [&]()
		{
			// What has been happening, as it is told: the factions' doings and the pilot's own.
			Rumour(TEXT("Red Kites hit Combine haulers off the Shoals."), FSpaceSystem::Shoals);
			Rumour(TEXT("A Concord patrol went out past Highport, 2 ships."), FSpaceSystem::Station);
			Rumour(FString::Printf(TEXT("Somebody in a %s shot a Red Kite raider out of the sky near %s."), *Ship->Class().Name, *PlaceNear(Ship->GetActorLocation())), -1, true);
			const bool bAsked = MenuStack.Find(TEXT("Ask for the news"));
			MenuStack.Pick();
			Check(bAsked && Factions.Heard().Num() >= 3 && MenuStack.Page().Title == TEXT("The news") && MenuStack.Page().Rows.Num() >= 4,
				FString::Printf(TEXT("asked for the news, the head of the place tells %d things, the pilot's own doing among them"), Factions.Heard().Num()));
		});
		Show(TEXT("13_trade"), [&]()
		{
			MenuStack.Close();
			if (Guard)
			{
				const int32 Had = PlayerPack.Num();
				OpenPack(Guard->Id, true);
				MenuStack.Right();
				MenuStack.Pick();
				Check(MenuStack.Page().bTwoPane && PlayerPack.MassKg() > 0.0, FString::Printf(TEXT("trading with %s from their own pack: %d kinds of thing carried, from %d"), *Guard->Name, PlayerPack.Num(), Had));
			}
		});
		if (TestNote >= Step * 2 && T >= 0.4 + 1.5 * Step)
		{
			MenuStack.Close();
			Next();
		}
	}
	else if (TestPhase == 4)
	{
		// --- mending the port engine by hand: aboard, at its panel, with the multi-tool.
		const int32 PortEngine = Machinery.BayOf(ESpaceBay::Engine, 0);
		const FSpaceBay& Bay = Machinery.Bays()[PortEngine];
		ASpaceCharacter::FCommands Walk;
		if (TestNote == 0)
		{
			Walker->StandAt(Ship->FromShipM(Bay.StandM + FVector(0.0, 0.0, 0.95)));
			Walker->bGroundFound = true;
			Walker->StandUpAboard(Ship->GetActorForwardVector());
			TestCredits = PlayerPack.Count(TEXT("spares"));
			TestLow = Bay.Health;
			TestNote = 1;
		}
		// Round to face the panel on the port wall, and a look down at it.
		if (T > 0.6 && T < 2.1)
		{
			const FVector Way = (Ship->FromShipM(Bay.PanelM) - (Walker->GetActorLocation() + Walker->GetActorUpVector() * 64.0)).GetSafeNormal(), Look = Walker->LookDirection(), Up = Walker->GetActorUpVector();
			const FVector FlatWay = FVector::VectorPlaneProject(Way, Up).GetSafeNormal(), FlatLook = FVector::VectorPlaneProject(Look, Up).GetSafeNormal();
			const double Turn = FMath::Atan2(FVector::DotProduct(FVector::CrossProduct(FlatLook, FlatWay), Up), FVector::DotProduct(FlatLook, FlatWay));
			Walk.YawRad = Turn * FMath::Min(1.0, 6.0 * DeltaSeconds);
			Walk.PitchRad = (FMath::Asin(FVector::DotProduct(Way, Up)) - FMath::Asin(FVector::DotProduct(Look, Up))) * FMath::Min(1.0, 6.0 * DeltaSeconds);
		}
		if (TestNote == 1 && T > 2.2)
		{
			const FString Prompt = Walker->FocusPrompt();
			Check(Prompt.StartsWith(TEXT("Mend the port engine")), FString::Printf(TEXT("at the port engine's panel the prompt is \"%s\""), *Prompt));
			Walk.bUse = true;
			TestNote = 2;
		}
		if (TestNote == 2 && T > 3.2)
		{
			Check(Ship->IsMending(), TEXT("the multi-tool is at work on it"));
			Picture(TEXT("14_mending"));
			TestNote = 3;
		}
		if (TestNote == 3 && (T > 26.0 || !Ship->IsMending()))
		{
			Check(Bay.Health > TestLow + 0.3 && PlayerPack.Count(TEXT("spares")) < TestCredits,
				FString::Printf(TEXT("the port engine mended from %.0f%% to %.0f%% in %.0f s, for %d spare parts"), TestLow * 100.0, Bay.Health * 100.f, T - 2.2, TestCredits - PlayerPack.Count(TEXT("spares"))));
			Next();
		}
		Walker->Script = Walk;
	}
	else if (TestPhase == 5)
	{
		// --- crew at work: an engineer hired, something broken, and the engineer goes and mends it.
		const int32 Cooler = Machinery.BayOf(ESpaceBay::Cooler);
		if (TestNote == 0 && T > 0.5)
		{
			Economy.Pay(30000);
			int32 Security = 0;
			bool bEngineer = false;
			for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, FSpaceSystem::Meridian})
			{
				TArray<FString> Wanted;
				for (const FSpaceCrew* Each : Economy.ForHire(Place))
				{
					if ((Each->Role == FSpaceCrew::ERole::Engineer && !bEngineer) || (Each->Role == FSpaceCrew::ERole::Security && Security < 2))
					{
						bEngineer = bEngineer || Each->Role == FSpaceCrew::ERole::Engineer;
						Security += Each->Role == FSpaceCrew::ERole::Security ? 1 : 0;
						Wanted.Add(Each->Name);
					}
				}
				for (const FString& Name : Wanted)
				{
					Economy.Hire(Place, Name);
				}
			}
			Check(bEngineer && Security >= 1 && Economy.Crew().Num() >= 2, FString::Printf(TEXT("hired an engineer and %d security: %d crew"), Security, Economy.Crew().Num()));
			// The pilot at the after end of the cabin, to watch; and the cooler broken.
			Walker->StandAt(Ship->FromShipM(FVector(-3.2, 0.0, 0.95)));
			Walker->bGroundFound = true;
			Walker->StandUpAboard(Ship->GetActorForwardVector());
			Machinery.Bays()[Cooler].Health = 0.3f;
			// (Stores for the work, in the hold: the pilot used their own on the engine.)
			Economy.Hold().Add(TEXT("spares"), 12);
			Economy.Hold().Add(TEXT("splice"), 4);
			TestLow = 0.3;
			TestNote = 1;
		}
		else if (TestNote == 1 && T > 7.0)
		{
			Check(CrewAboard.Num() == Economy.Crew().Num(), FString::Printf(TEXT("%d of the crew at their posts aboard"), CrewAboard.Num()));
			Picture(TEXT("15_engineer"));
			TestNote = 2;
		}
		else if (TestNote == 2 && (T > 75.0 || Machinery.Bays()[Cooler].Health > 0.9f))
		{
			Check(Machinery.Bays()[Cooler].Health > 0.75f, FString::Printf(TEXT("the engineer mended the cooler from 30%% to %.0f%% in %.0f s"), Machinery.Bays()[Cooler].Health * 100.f, T));
			Next();
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (TestPhase == 6)
	{
		// --- boarders: raiders put aboard, and the ship's security meet them.
		if (TestNote == 0 && T > 0.5)
		{
			if (!Ship->HasPilot())
			{
				Ship->SeatPilot(Walker); // behind the cockpit door, out of it
			}
			StartBoarding(2);
			Check(Boarders.Num() == 2, TEXT("two raiders are aboard"));
			TestNote = 1;
		}
		else if (TestNote == 1 && (Boarders.IsEmpty() || T > 120.0))
		{
			int32 Dead = 0;
			for (const FSpacePerson& Each : Factions.People())
			{
				Dead += Each.Role == TEXT("raider") && !Each.bAlive ? 1 : 0;
			}
			Check(Boarders.IsEmpty(), FString::Printf(TEXT("the boarding was over in %.0f s: %d raiders dead, %d crew left"), T, Dead, Economy.Crew().Num()));
			Next();
		}
	}
	else if (TestPhase == 7)
	{
		// --- a crewed ship: the Halcyon bought, her bridge, her engine room, her engineer at work in it.
		if (!SpaceShips::Has(TEXT("halcyon")))
		{
			UE_LOG(LogSpaceSystems, Display, TEXT("[systems] the Halcyon has not been built: nothing to check of her"));
			Next();
		}
		else if (TestNote == 0 && T > 0.5)
		{
			if (!Ship->HasPilot())
			{
				Ship->SeatPilot(Walker);
			}
			Economy.Pay(500000);
			// (An engineer for her, if the boarders did for the last one.)
			if (Economy.Skill(FSpaceCrew::ERole::Engineer) == 0)
			{
				for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Anchorage, FSpaceSystem::Outpost, FSpaceSystem::Meridian})
				{
					FString Wanted;
					for (const FSpaceCrew* Each : Economy.ForHire(Place))
					{
						Wanted = Each->Role == FSpaceCrew::ERole::Engineer && Wanted.IsEmpty() ? Each->Name : Wanted;
					}
					if (!Wanted.IsEmpty() && Economy.Skill(FSpaceCrew::ERole::Engineer) == 0)
					{
						Economy.Hire(Place, Wanted);
					}
				}
			}
			const int32 Had = Economy.Credits();
			const FString Why = CannotBuyShip(FSpaceSystem::Outpost, TEXT("halcyon"));
			Check(Why.IsEmpty() && BuyShip(FSpaceSystem::Outpost, TEXT("halcyon")) && Ship->Class().Id == TEXT("halcyon"),
				FString::Printf(TEXT("bought the Halcyon for %d cr%s: %d bays, %d lines, %d berths, %.0f t hold"), Had - Economy.Credits(), Why.IsEmpty() ? TEXT("") : *(TEXT(" (") + Why + TEXT(")")),
					Ship->Machinery().Bays().Num(), Ship->Machinery().Conduits().Num(), Ship->Class().Berths, Ship->Class().HoldKg / 1000.0));
			// (Stores for her engineer: what was in the old ship's hold is laid up with her.)
			Economy.Hold().Add(TEXT("spares"), 12);
			Economy.Hold().Add(TEXT("splice"), 4);
			Check(Ship->Class().Turrets.Num() == 2 && Ship->Class().WalkNodes.Num() > 40 && Ship->Class().Posts.Num() >= 6,
				FString::Printf(TEXT("her plans give %d turrets, %d posts for crew and %d points to walk by"), Ship->Class().Turrets.Num(), Ship->Class().Posts.Num(), Ship->Class().WalkNodes.Num()));
			TestNote = 1;
		}
		else if (TestNote == 1 && T > 1.5 && TestPictures == 0)
		{
			// And a navigator and a gunner, to take her bridge and a turret.
			for (const FSpaceCrew::ERole Wanted : {FSpaceCrew::ERole::Navigator, FSpaceCrew::ERole::Gunner})
			{
				for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Anchorage, FSpaceSystem::Outpost, FSpaceSystem::Meridian})
				{
					FString Name;
					for (const FSpaceCrew* Each : Economy.ForHire(Place))
					{
						Name = Each->Role == Wanted && Name.IsEmpty() ? Each->Name : Name;
					}
					if (!Name.IsEmpty() && Economy.Skill(Wanted) == 0)
					{
						Economy.Hire(Place, Name);
					}
				}
			}
			TestPictures = 1;
		}
		else if (TestNote == 1 && T > 3.5)
		{
			Picture(TEXT("16_halcyon_bridge"));
			TestNote = 2;
		}
		else if (TestNote == 2 && T > 4.5)
		{
			// Outside, off her port bow, to look at her.
			Ship->UnseatPilot();
			const FVector Off = Ship->FromShipM(FVector(34.0, -30.0, -3.0));
			Walker->Place(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(Off)), planet::normalized(PlanetUnreal::ToPlanetPosition((Ship->GetActorLocation() - Off).GetSafeNormal() * 100.0)));
			TestNote = 3;
		}
		else if (TestNote == 3 && T > 7.5)
		{
			Picture(TEXT("17_halcyon"));
			TestNote = 4;
		}
		else if (TestNote == 4 && T > 8.5)
		{
			// Into her engine room, by the reactor, with a coupling broken for the engineer to find.
			const int32 Plant = Ship->Machinery().BayOf(ESpaceBay::PowerPlant);
			const FVector Stand = Ship->Machinery().Bays()[Plant].StandM;
			Walker->StandAt(Ship->FromShipM(Stand + FVector(2.2, 0.0, 0.95)));
			Walker->bGroundFound = true;
			Walker->StandUpAboard(-Ship->GetActorForwardVector());
			const int32 Engine = Ship->Machinery().BayOf(ESpaceBay::Engine, 1);
			Ship->Machinery().Bays()[Engine].Health = 0.25f;
			TestLow = 0.25;
			TestNote = 5;
		}
		else if (TestNote == 5 && T > 12.0)
		{
			Check(Walker->IsAboard(), TEXT("the pilot stands in her engine room"));
			Picture(TEXT("18_halcyon_engines"));
			TestNote = 6;
		}
		else if (TestNote == 6)
		{
			const int32 Engine = Ship->Machinery().BayOf(ESpaceBay::Engine, 1);
			const float Now = Ship->Machinery().Bays()[Engine].Health;
			if (T > 110.0 || Now > 0.9f)
			{
				Check(Now > 0.6f, FString::Printf(TEXT("the engineer crossed the ship and mended the %s from 25%% to %.0f%% in %.0f s"), *Ship->Machinery().Bays()[Engine].Name.ToLower(), Now * 100.f, T - 8.5));
				Picture(TEXT("19_halcyon_engineer"));
				TestNote = 7;
				TestLogAt = T;
			}
		}
		else if (TestNote == 7 && T > TestLogAt + 1.5)
		{
			// A look at her bridge from behind the crew's seats, to see them at their stations (once they have got there).
			TestNote = 8;
			TestLogAt = T;
		}
		else if (TestNote == 8 && T > TestLogAt + 36.0 && T <= TestLogAt + 40.0)
		{
			const FVector From = Ship->FromShipM(FVector(12.6, 0.3, 1.75));
			Camera->SetActorLocationAndRotation(From, FRotationMatrix::MakeFromXZ(Ship->FromShipM(FVector(17.5, 0.0, 1.1)) - From, Ship->GetActorUpVector()).Rotator());
			Camera->GetCameraComponent()->SetFieldOfView(88.f);
			GetWorld()->GetFirstPlayerController()->SetViewTarget(Camera);
		}
		else if (TestNote == 8 && T > TestLogAt + 40.0)
		{
			// (Two watches: those on watch at their stations, those off it at the mess or in their berths.)
			int32 Seated = 0;
			int32 OffWatch = 0;
			for (const TPair<FString, TObjectPtr<ASpaceNpc>>& Each : CrewAboard)
			{
				const bool bOff = IsValid(Each.Value) && (Each.Value->Duty().Kind == ASpaceNpc::FDuty::EKind::Mess || Each.Value->Duty().Kind == ASpaceNpc::FDuty::EKind::Galley
					|| Each.Value->Duty().Kind == ASpaceNpc::FDuty::EKind::Rest);
				OffWatch += bOff ? 1 : 0;
				Seated += IsValid(Each.Value) && !bOff && Each.Value->IsSeated() ? 1 : 0;
			}
			// (Parked, the watches stand down and see to the ship or to each other: then all of them have to be aboard and up to something.)
			Check((Seated >= 1 && Seated + OffWatch >= 2) || (Ship->IsLanded() && CrewAboard.Num() == Economy.Crew().Num()), FString::Printf(TEXT("%d of her %d crew are sat at their stations, %d off watch (%d hired)"), Seated, CrewAboard.Num(), OffWatch,
				Economy.Crew().Num()));
			Picture(TEXT("19b_halcyon_crew"));
			TestNote = 9;
			TestLogAt = T;
		}
		else if (TestNote == 9 && T > TestLogAt + 1.5)
		{
			GetWorld()->GetFirstPlayerController()->SetViewTarget(Walker);
			Next();
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (TestPhase == 8)
	{
		// --- another ship: the Shrike bought at the yard, climbed into from the ground, and flown.
		ASpaceCharacter::FCommands Walk;
		ASpaceShip::FCommands Fly;
		if (TestNote == 0 && Ship->HasPilot())
		{
			Ship->UnseatPilot();
		}
		if (!SpaceShips::Has(TEXT("shrike")))
		{
			UE_LOG(LogSpaceSystems, Display, TEXT("[systems] the Shrike has not been built: nothing to check of her"));
			Next();
		}
		else if (TestNote == 0 && T > 0.5)
		{
			// Out of the Wyvern first: thirty paces off her port bow, looking back at the pad.
			const FVector Off = Ship->FromShipM(FVector(9.0, -12.0, 0.0));
			Walker->Place(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(Off)), planet::normalized(PlanetUnreal::ToPlanetPosition((Ship->GetActorLocation() - Off).GetSafeNormal() * 100.0)));
			Economy.Pay(70000);
			OpenServices(FSpaceSystem::Outpost, TEXT("mechanic"));
			MenuStack.Find(TEXT("Ships"));
			MenuStack.Pick();
			Check(MenuStack.Find(TEXT("Shrike")), TEXT("the yard has the Shrike for sale"));
			TestNote = 1;
		}
		else if (TestNote == 1 && T > 1.8)
		{
			Picture(TEXT("20_ships"));
			TestNote = 2;
		}
		else if (TestNote == 2 && T > 2.4)
		{
			const int32 Had = Economy.Credits();
			MenuStack.Pick();
			MenuStack.Close();
			Check(Ship->Class().Id.StartsWith(TEXT("shrike")) && LaidUp.Num() >= 1 && (LaidUp[0].Class == TEXT("wyvern_v7") || LaidUp[0].Class == TEXT("wyvern")) && Ship->Machinery().Bays().Num() >= 14 && Ship->IsLanded(),
				FString::Printf(TEXT("bought the Shrike for %d cr: %d bays, %d other ships laid up at %s"), Had - Economy.Credits(), Ship->Machinery().Bays().Num(), LaidUp.Num(),
					LaidUp.Num() > 0 ? *System.Place(LaidUp[0].Place).Name : TEXT("?")));
			TestNote = 3;
		}
		else if (TestNote == 3 && T > 4.4)
		{
			Picture(TEXT("21_shrike"));
			TestNote = 4;
		}
		else if (TestNote == 4 && T > 5.2)
		{
			// To the foot of her ladder.
			const FVector Foot = Ship->FromShipM(Ship->RampFootM() + FVector(0.0, -0.5, 0.0));
			// (Set down on the pad itself: Place() would wait for bare ground, which lies under it.)
			Walker->PlaceOnFloor(Planet, Foot, Ship->GetActorRightVector());
			TestNote = 5;
		}
		else if (TestNote == 5 && T > 7.4)
		{
			const FString Prompt = Walker->FocusPrompt();
			Check(Prompt.StartsWith(TEXT("Climb into")), FString::Printf(TEXT("at the foot of her ladder the prompt is \"%s\" (stands at %s in her metres, board %s, by the seat %d, carrying %d, aboard %d)"), *Prompt,
				*Ship->ToShipM(Walker->GetActorLocation()).ToCompactString(), *Ship->Class().BoardM.ToCompactString(), Ship->IsBySeat(Walker->GetActorLocation()), Walker->IsCarrying(), Walker->IsAboard()));
			Walk.bUse = true;
			TestNote = 6;
		}
		else if (TestNote == 6 && T > 8.4)
		{
			if (!Ship->HasPilot())
			{
				Ship->SeatPilot(Walker);
			}
			Check(Ship->HasPilot(), TEXT("the pilot is in her seat"));
			TestNote = 7;
		}
		else if (TestNote == 7 && T > 9.6)
		{
			Picture(TEXT("22_shrike_cockpit"));
			TestNote = 8;
		}
		if (TestNote >= 8)
		{
			// Up and away.
			Fly.Up = T < 14.0 ? 1.0 : 0.0;
			Fly.Forward = T > 12.0 ? 1.0 : 0.0;
			Fly.PitchRad = T > 12.0 && T < 15.0 ? 0.12 * DeltaSeconds : 0.0;
			if (TestNote == 8 && T > 19.0)
			{
				Picture(TEXT("23_shrike_flying"));
				TestNote = 9;
			}
			if (TestNote == 9 && T > 20.5)
			{
				Check(!Ship->IsLanded() && Ship->AltitudeM() > 40.0 && Ship->SpeedMps() > 30.0 && Ship->TopSpeedMps() > 1.2 * FMath::Clamp(25.0 + Ship->ClearanceM() * 0.35, 25.0, 4000.0),
					FString::Printf(TEXT("the Shrike flies: %.0f m up at %.0f m/s, good for %.0f m/s here"), Ship->AltitudeM(), Ship->SpeedMps(), Ship->TopSpeedMps()));
				Next();
			}
		}
		Walker->Script = Walk;
		if (Ship->HasPilot())
		{
			Ship->Script = Fly;
		}
	}
	else if (TestPhase == 9)
	{
		// --- shooting someone who was no threat: the place takes it badly, and its watch turn out.
		const FSpacePerson* Hand = TestNote > 0 ? Factions.Person(TestPictures) : nullptr;
		for (const FSpacePerson& Each : Factions.People())
		{
			if (!Hand && Each.Place == FSpaceSystem::Outpost && Each.Role == TEXT("worker") && Each.bAlive)
			{
				Hand = &Each;
				TestPictures = Each.Id; // (remembered: once they are dead, looking again would find someone else)
			}
		}
		if (TestNote == 0 && !Hand)
		{
			Check(false, TEXT("there is a hand at Fallow to try the watch with"));
			Next();
		}
		else if (TestNote == 0)
		{
			TestCredits = Factions.Standing(ESpaceFaction::Freeholders);
			for (AActor* Each : Outpost->Folk())
			{
				ASpaceNpc* Npc = Cast<ASpaceNpc>(Each);
				if (Npc && Npc->Person() == Hand->Id)
				{
					Npc->TakeHit(500.0, Npc->GetActorLocation(), Walker);
				}
			}
			TestNote = 1;
		}
		if (TestNote == 1 && T > 1.5)
		{
			int32 Watch = 0;
			for (AActor* Each : Outpost->Folk())
			{
				const ASpaceNpc* Npc = Cast<ASpaceNpc>(Each);
				Watch += Npc && Npc->IsHostile() ? 1 : 0;
			}
			Check(Hand && !Hand->bAlive && Factions.Standing(ESpaceFaction::Freeholders) < TestCredits && IsAlarmed(FSpaceSystem::Outpost) && Watch >= 1,
				FString::Printf(TEXT("a hand shot dead: the Freeholders go from %+d to %+d, the alarm is up, and %d of the watch are out for the pilot"), TestCredits,
					Factions.Standing(ESpaceFaction::Freeholders), Watch));
			// --- work for the factions: offered, taken, done and paid.
			for (const ESpaceFaction Each : {ESpaceFaction::Concord, ESpaceFaction::Combine, ESpaceFaction::Freeholders, ESpaceFaction::Guild})
			{
				Factions.Adjust(Each, 60.0 - Factions.Standing(Each));
			}
			Factions.TakeNews();
			Factions.OfferWork([this](const int32 Place) { return System.Place(Place).Name; });
			const int32 Offered = Factions.Commissions().Num();
			int32 Strike = -1;
			int32 Dispatch = -1;
			for (const FSpaceCommission& Each : Factions.Commissions())
			{
				const bool bFree = Factions.CannotTake(Each).IsEmpty();
				Strike = Strike < 0 && bFree && Each.Kind == FSpaceCommission::EKind::Strike && Each.Against == ESpaceFaction::Kites ? Each.Id : Strike;
				Dispatch = Dispatch < 0 && bFree && Each.Kind == FSpaceCommission::EKind::Dispatch ? Each.Id : Dispatch;
			}
			Check(Offered >= 12 && Strike > 0, FString::Printf(TEXT("the factions have %d pieces of work on offer"), Offered));
			if (const FSpaceCommission* Work = Factions.Commission(Strike))
			{
				const FString Title = Work->Title;
				const int32 Ships = Work->Count;
				const ESpaceFaction For = Work->For;
				const int32 Stood = Factions.Standing(For);
				const bool bTook = Factions.TakeWork(Strike, PlayerPack);
				for (int32 Index = 0; Index < Ships; ++Index)
				{
					Factions.ShipDown(ESpaceFaction::Kites);
				}
				const int32 Paid = Factions.TakePay();
				Check(bTook && Paid > 0 && !Factions.Commission(Strike) && Factions.Standing(For) > Stood,
					FString::Printf(TEXT("\"%s\" for the %s: %d raiders down, %d cr paid, standing %+d to %+d"), *Title, FSpaceFactions::Info(For).Short, Ships, Paid, Stood, Factions.Standing(For)));
			}
			if (const FSpaceCommission* Work = Factions.Commission(Dispatch))
			{
				const FString Title = Work->Title;
				const int32 Item = Work->Item;
				const FSpacePerson* To = Factions.Leader(Work->Place);
				const bool bTook = Factions.TakeWork(Dispatch, PlayerPack);
				const int32 Carried = PlayerPack.Count(Item);
				const bool bWaiting = To && Factions.DispatchFor(To->Id) != nullptr;
				const bool bGiven = To && Factions.HandOver(To->Id, PlayerPack);
				Check(bTook && Carried == 1 && bWaiting && bGiven && PlayerPack.Count(Item) == 0 && Factions.TakePay() > 0,
					FString::Printf(TEXT("\"%s\": the dispatch carried to %s and put in their hand"), *Title, To ? *To->Name : TEXT("nobody")));
			}
			else
			{
				UE_LOG(LogSpaceSystems, Display, TEXT("[systems] (no dispatch on offer this time)"));
			}
			Factions.TakeNews();
			Factions.OfferWork([this](const int32 Place) { return System.Place(Place).Name; });
			MenuStack.Open([this](FSpaceMenuPage& Page) { FactionPage(Page, ESpaceFaction::Concord, FSpaceSystem::Station); Page.Status = BooksStatus(); });
			TestNote = 2;
			TestLogAt = T;
		}
		else if (TestNote == 2 && T > TestLogAt + 1.2)
		{
			Picture(TEXT("24_commissions"));
			TestNote = 3;
		}
		else if (TestNote == 3 && T > TestLogAt + 2.4)
		{
			MenuStack.Close();
			// --- a place changing hands: the Guild's grip on the Anchorage fails, and the Combine has it.
			const FSpaceHold* Held = Factions.Hold(FSpaceSystem::Anchorage);
			const FSpacePerson* Was = Factions.Leader(FSpaceSystem::Anchorage);
			const FString WasName = Was ? Was->Name : FString();
			const double Before = Held ? Held->Grip : -1.0;
			const int32 Told = Factions.Heard().Num();
			// (The news keeps only its latest few items: with the world running it is full, so what is new is told by its last line.)
			const FString LastTold = Factions.Heard().IsEmpty() ? FString() : Factions.Heard().Last().Line;
			Check(Held && Held->Rival == ESpaceFaction::Combine && Factions.Owner(FSpaceSystem::Anchorage) == ESpaceFaction::Guild && Before > 40.0,
				FString::Printf(TEXT("the Anchorage is the Guild's, its grip %s (%.0f), and the Combine wants it"), Held ? FSpaceFactions::GripName(Held->Grip) : TEXT("?"), Before));
			Factions.Press(FSpaceSystem::Anchorage, -30.0);
			TickHolds();
			const bool bShaken = Factions.Owner(FSpaceSystem::Anchorage) == ESpaceFaction::Guild && (Factions.Heard().Num() > Told || (!Factions.Heard().IsEmpty() && Factions.Heard().Last().Line != LastTold));
			Factions.Press(FSpaceSystem::Anchorage, -100.0);
			TickHolds();
			Held = Factions.Hold(FSpaceSystem::Anchorage);
			const FSpacePerson* Runs = Factions.Leader(FSpaceSystem::Anchorage);
			int32 Staff = 0;
			int32 Turned = 0;
			for (const FSpacePerson& Each : Factions.People())
			{
				if (Each.Place == FSpaceSystem::Anchorage && Each.Spot >= 0 && Each.Role != TEXT("traveller"))
				{
					++Staff;
					Turned += Each.Faction == ESpaceFaction::Combine ? 1 : 0;
				}
			}
			Check(bShaken && Factions.Owner(FSpaceSystem::Anchorage) == ESpaceFaction::Combine && Held && Held->Rival == ESpaceFaction::Guild && Held->Changes == 1 && Staff > 0 && Turned == Staff
				&& (!Runs || (Runs->Faction == ESpaceFaction::Combine && Runs->Name != WasName)),
				FString::Printf(TEXT("pressed until the grip failed, it went to the Combine: %d of its %d people are theirs now, %s runs it in place of %s, and the Guild is the one waiting"),
					Turned, Staff, Runs ? *Runs->Name : TEXT("nobody yet"), *WasName));
			FSpaceFactions Kept;
			Kept.Build(20261115u);
			Kept.SetOwner(FSpaceSystem::Anchorage, ESpaceFaction::Guild);
			Kept.Contest(FSpaceSystem::Anchorage, ESpaceFaction::Combine);
			Kept.Load(Factions.Save());
			Check(Kept.Owner(FSpaceSystem::Anchorage) == ESpaceFaction::Combine && Kept.Hold(FSpaceSystem::Anchorage) && Kept.Hold(FSpaceSystem::Anchorage)->Rival == ESpaceFaction::Guild
				&& Kept.Heard().Num() == Factions.Heard().Num(), TEXT("a kept game remembers who holds what, and what has been said about it"));
			Next();
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else
	{
		UE_LOG(LogSpaceSystems, Display, TEXT("[systems] %s"), TestFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceSystems, Display, TEXT("[systems] done"));
		FPlatformMisc::RequestExitWithStatus(true, TestFailures == 0 ? 0 : 1);
	}
}
