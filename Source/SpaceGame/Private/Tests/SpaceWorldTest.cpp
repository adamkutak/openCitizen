// The world left to run by itself for days of game time, with nobody playing: does it carry its goods, dig its
// rocks, feed its people, fight its wars and keep through a save? Everything it did is written to the log.
#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "PlanetSizes.h"
#include "Misc/AutomationTest.h"
#include "SpaceEconomy.h"
#include "SpaceFactions.h"
#include "SpaceItems.h"
#include "SpaceSky.h"
#include "SpaceSystem.h"
#include "SpaceWorld.h"

namespace
{
	struct FTestWorld
	{
		FSpaceSystem System;
		FSpaceFactions Factions;
		FSpaceEconomy Economy;
		FSpaceWorld World;

		void Build(const uint32 Seed)
		{
			const planet::Vec3d ToSun = planet::normalized(planet::Vec3d(1.0, 0.25, 0.1));
			System.Build(ToSun * ASpaceSky::SunDistanceM, planet::normalized(planet::Vec3d(0.2, 0.3, 0.93)), planet::kArdenRadiusM);
			System.SetOutpost(planet::normalized(planet::Vec3d(0.2, 0.3, 0.93)), 300.0);
			System.SetCity(planet::normalized(planet::Vec3d(0.25, 0.28, 0.92)), 120.0);
			System.SetCamp(planet::normalized(planet::Vec3d(0.1, 0.4, 0.91)), 600.0);
			const FSpacePlace& Moon = System.Place(FSpaceSystem::Moon);
			System.SetTycho(Moon.CentreM + planet::normalized(planet::Vec3d(0.0, 0.0, 1.0)) * (Moon.RadiusM + 2000.0));
			const FSpacePlace& Cinder = System.Place(FSpaceSystem::Cinder);
			System.SetKiln(Cinder.CentreM + planet::normalized(planet::Vec3d(0.0, 1.0, 0.0)) * (Cinder.RadiusM + 1500.0));
			Factions.Build(Seed);
			Factions.SetOwner(FSpaceSystem::Station, ESpaceFaction::Concord);
			Factions.SetOwner(FSpaceSystem::Outpost, ESpaceFaction::Freeholders);
			Factions.SetOwner(FSpaceSystem::Anchorage, ESpaceFaction::Guild);
			Factions.SetOwner(FSpaceSystem::Camp, ESpaceFaction::Kites);
			Factions.SetOwner(FSpaceSystem::Meridian, ESpaceFaction::Combine);
			Factions.SetOwner(FSpaceSystem::Tycho, ESpaceFaction::Concord);
			Factions.SetOwner(FSpaceSystem::Kiln, ESpaceFaction::Guild);
			Factions.SetHaunts({FSpaceSystem::Shoals, FSpaceSystem::Rings, FSpaceSystem::Station, FSpaceSystem::Anchorage});
			Economy.SetHaunts({FSpaceSystem::Shoals, FSpaceSystem::Rings}, {TEXT("Shoals"), TEXT("Rings")});
			Economy.Build(FSpaceSystem::Station, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, Seed + 1, FSpaceSystem::Meridian, FSpaceSystem::Tycho, FSpaceSystem::Kiln);
			for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, FSpaceSystem::Meridian, FSpaceSystem::Tycho, FSpaceSystem::Kiln})
			{
				Economy.SetOwner(Place, static_cast<int32>(Factions.Owner(Place)));
			}
			World.Build(System, Economy, Factions, Seed + 2);
		}

		void Run(const double Seconds, TArray<FString>& News)
		{
			for (double T = 0.0; T < Seconds; T += 5.0)
			{
				Economy.Tick(5.0);
				Factions.Tick(5.0);
				World.Tick(5.0, System, Economy, Factions);
				const FString Said = World.TakeNews();
				if (!Said.IsEmpty())
				{
					News.Add(FString::Printf(TEXT("day %d: %s"), Economy.Day(), *Said));
				}
				for (const FSpaceClash& Clash : World.TakeClashes())
				{
					News.Add(FString::Printf(TEXT("day %d: %s"), Economy.Day(), *Clash.Line));
				}
			}
		}
	};

	void Report(FAutomationTestBase& Test, FTestWorld& W)
	{
		static const TCHAR* Short[] = {TEXT("food"), TEXT("water"), TEXT("meds"), TEXT("parts"), TEXT("chips"), TEXT("fuel"), TEXT("ore"), TEXT("lume"), TEXT("alloy"), TEXT("lux"),
			TEXT("plate"), TEXT("drive"), TEXT("ord")};
		for (const FSpaceSettlement& Town : W.World.Settlements())
		{
			FString Line = FString::Printf(TEXT("%-8s %-16s %-10s pop %5.1fk  prosperity %3.0f  garrison %4.1f |"), *W.World.Stars()[Town.Star].Name, *W.World.PlaceName(Town.Place),
				FSpaceFactions::Info(W.Factions.Owner(Town.Place)).Short, Town.Population, Town.Prosperity, Town.Garrison);
			for (int32 Good = 0; Good < static_cast<int32>(ESpaceGood::Count); ++Good)
			{
				const FSpaceStock& Stock = Town.bOwnStock ? Town.Goods[Good] : (W.Economy.StockAt(Town.Place, static_cast<ESpaceGood>(Good)) ? *W.Economy.StockAt(Town.Place, static_cast<ESpaceGood>(Good)) : Town.Goods[Good]);
				if (Stock.Target > 0.0)
				{
					Line += FString::Printf(TEXT(" %s %.0f/%.0f%s"), Short[Good], Stock.Stock, Stock.Target, Town.Short[Good] > 0.2 ? TEXT("!") : TEXT(""));
				}
			}
			Test.AddInfo(Line);
		}
		for (const FSpaceField& Rocks : W.World.Fields())
		{
			Test.AddInfo(FString::Printf(TEXT("%s: water %.0f, ore %.0f, lumenite %.0f left"), *W.World.PlaceName(Rocks.Place), Rocks.Reserve[static_cast<int32>(ESpaceGood::Water)],
				Rocks.Reserve[static_cast<int32>(ESpaceGood::Ferrite)], Rocks.Reserve[static_cast<int32>(ESpaceGood::Lumenite)]));
		}
		for (int32 Index = 0; Index < static_cast<int32>(ESpaceFaction::Count); ++Index)
		{
			if (!FSpaceFactions::Exists(static_cast<ESpaceFaction>(Index)))
			{
				continue;
			}
			const FSpaceRealm& Realm = W.World.Realm(static_cast<ESpaceFaction>(Index));
			FString Wars;
			for (int32 Other = 0; Other < static_cast<int32>(ESpaceFaction::Count); ++Other)
			{
				if (FSpaceFactions::Exists(static_cast<ESpaceFaction>(Other)) && W.Factions.AtWar(static_cast<ESpaceFaction>(Index), static_cast<ESpaceFaction>(Other)))
				{
					Wars += FString(FSpaceFactions::Info(static_cast<ESpaceFaction>(Other)).Short) + TEXT(" ");
				}
			}
			Test.AddInfo(FString::Printf(TEXT("%-12s treasury %6d  weariness %3.0f  target %d  at war with: %s"), FSpaceFactions::Info(static_cast<ESpaceFaction>(Index)).Short,
				Realm.Treasury, Realm.Weariness, Realm.Target, *Wars));
		}
		for (const FSpaceLord& Who : W.World.Lords())
		{
			Test.AddInfo(FString::Printf(TEXT("  %-34s %-8s loyalty %4.0f renown %4d battles %d/%d %s%s"), *Who.Name, FSpaceFactions::Info(Who.Faction).Short, Who.Loyalty, Who.Renown,
				Who.Won, Who.Battles, Who.HeldBy < ESpaceFaction::Count ? TEXT("HELD ") : TEXT(""), Who.Fleet > 0 ? TEXT("out with a host") : TEXT("")));
		}
		int32 Count[5] = {};
		for (const FSpaceFleet& Each : W.World.Fleets())
		{
			++Count[static_cast<int32>(Each.Kind)];
		}
		Test.AddInfo(FString::Printf(TEXT("fleets: %d haulers, %d miners, %d patrols, %d raiders, %d hosts; %d t sold, %d t mined, %d sieges, %d places taken; %d ship orders done"),
			Count[0], Count[1], Count[2], Count[3], Count[4], W.World.TonnesSold(), W.World.TonnesMined(), W.World.Sieges(), W.World.PlacesTaken(), W.World.ShipsBuilt()));
		for (const FSpaceOrder& Each : W.World.Orders())
		{
			Test.AddInfo(FString::Printf(TEXT("  on the slips at %s: %s for the %s, %.0f h of work left, waiting on %.0f t plating, %.0f t drives, %.0f t ordnance"),
				*W.World.PlaceName(Each.Yard), FSpaceWorld::ClassName(Each.Class), FSpaceFactions::Info(Each.Buyer).Short, Each.Hours, Each.Need[static_cast<int32>(ESpaceGood::Plating)],
				Each.Need[static_cast<int32>(ESpaceGood::Drives)], Each.Need[static_cast<int32>(ESpaceGood::Ordnance)]));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldRunsTest, "SpaceGame.World.Runs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldRunsTest::RunTest(const FString& Parameters)
{
	FTestWorld W;
	W.Build(20261119u);
	TestEqual(TEXT("a galaxy of ten systems"), W.World.Stars().Num(), 10);
	TestTrue(FString::Printf(TEXT("places are lived in across it (%d)"), W.World.Settlements().Num()), W.World.Settlements().Num() >= 20);
	TestTrue(FString::Printf(TEXT("there are fleets (%d)"), W.World.Fleets().Num()), W.World.Fleets().Num() >= 40);
	TestTrue(FString::Printf(TEXT("every realm has lords (%d)"), W.World.Lords().Num()), W.World.Lords().Num() >= 30);
	TestEqual(TEXT("Helion is one of them"), W.World.Stars()[W.World.HomeStar()].Name, FString(TEXT("Helion")));
	TArray<FString> News;
	W.Run(FSpaceEconomy::DaySeconds * 12.0, News);
	AddInfo(TEXT("--- after twelve days ---"));
	Report(*this, W);
	for (int32 Index = 0; Index < News.Num() && Index < 120; ++Index)
	{
		AddInfo(News[Index]);
	}
	TestTrue(FString::Printf(TEXT("goods are carried between places (%d t sold)"), W.World.TonnesSold()), W.World.TonnesSold() > 300);
	TestTrue(FString::Printf(TEXT("the fields are mined (%d t)"), W.World.TonnesMined()), W.World.TonnesMined() > 150);
	double Mean = 0.0;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		Mean += Town.Prosperity / W.World.Settlements().Num();
	}
	TestTrue(FString::Printf(TEXT("the places are not starving (mean prosperity %.0f)"), Mean), Mean > 30.0);
	TestTrue(FString::Printf(TEXT("things happen (%d lines of news)"), News.Num()), News.Num() > 10);
	// Goods move between systems, and the chain reaches ship components.
	int32 Crossed = 0;
	for (const FSpaceFleet& Each : W.World.Fleets())
	{
		Crossed += Each.Moving() && W.World.StarOf(Each.From) != W.World.StarOf(Each.To) ? 1 : 0;
	}
	double Plating = 0.0;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		const FSpaceStock* Held = W.Economy.StockAt(Town.Place, ESpaceGood::Plating);
		Plating += Held && Town.Star != W.World.HomeStar() ? Held->Stock : 0.0;
	}
	TestTrue(FString::Printf(TEXT("fleets are on their way between systems (%d now)"), Crossed), Crossed > 0);
	TestTrue(FString::Printf(TEXT("the foundries are rolling hull plating (%.0f t in store)"), Plating), Plating > 50.0);
	TestTrue(FString::Printf(TEXT("the yards hand over ships built from components (%d orders done)"), W.World.ShipsBuilt()), W.World.ShipsBuilt() > 0);
	// Work on Helion's boards made from what is going on: relief for places going short, bounties on real pirate fleets.
	int32 Relief = 0;
	int32 Bounties = 0;
	for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, FSpaceSystem::Meridian, FSpaceSystem::Tycho, FSpaceSystem::Kiln})
	{
		for (const FSpaceJob* Job : W.Economy.Board(Place))
		{
			if (Job->WorldKey != 0)
			{
				AddInfo(FString::Printf(TEXT("on the board at %s: %s (%d cr)"), *W.World.PlaceName(Place), *Job->Title, Job->Reward));
				Relief += Job->Kind == FSpaceJob::EKind::Supply ? 1 : 0;
				Bounties += Job->Kind == FSpaceJob::EKind::Bounty && Job->Fleet > 0 ? 1 : 0;
			}
		}
	}
	TestTrue(FString::Printf(TEXT("the world posts its own work (%d relief, %d bounties on real fleets)"), Relief, Bounties), Relief + Bounties > 0);

	// Kept and read back: the same world.
	const TSharedRef<FJsonObject> Kept = W.World.Save();
	FTestWorld Again;
	Again.Build(20261119u);
	Again.World.Load(Kept);
	TestEqual(TEXT("the fleets are kept"), Again.World.Fleets().Num(), W.World.Fleets().Num());
	TestEqual(TEXT("the lords are kept"), Again.World.Lords().Num(), W.World.Lords().Num());
	bool bSame = true;
	for (int32 Index = 0; Index < W.World.Settlements().Num(); ++Index)
	{
		bSame &= FMath::IsNearlyEqual(W.World.Settlements()[Index].Prosperity, Again.World.Settlements()[Index].Prosperity, 0.01)
			&& W.World.Settlements()[Index].Lord == Again.World.Settlements()[Index].Lord;
	}
	TestTrue(TEXT("the places are kept as they were"), bSame);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldWarTest, "SpaceGame.World.War", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldWarTest::RunTest(const FString& Parameters)
{
	// A war of the Combine on the Guild, with the Combine's border war on the Freeholders already going on.
	FTestWorld W;
	W.Build(777u);
	W.World.ForceWar(ESpaceFaction::Combine, ESpaceFaction::Guild, W.Factions);
	TArray<FString> News;
	W.Run(FSpaceEconomy::DaySeconds * 10.0, News);
	Report(*this, W);
	for (int32 Index = 0; Index < News.Num() && Index < 150; ++Index)
	{
		AddInfo(News[Index]);
	}
	int32 Battles = 0;
	for (const FSpaceLord& Who : W.World.Lords())
	{
		Battles += Who.Battles;
	}
	TestTrue(FString::Printf(TEXT("lords take hosts out and fight (%d battles)"), Battles), Battles > 0);
	TestTrue(FString::Printf(TEXT("places are besieged (%d sieges)"), W.World.Sieges()), W.World.Sieges() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldVassalTest, "SpaceGame.World.Vassal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldVassalTest::RunTest(const FString& Parameters)
{
	// A pilot sworn to the Combine, of good rank and talked of, while the Combine makes war on the Guild: given a place
	// the Combine takes, and paid from it.
	FTestWorld W;
	W.Build(777u);
	W.World.SetPlayer(ESpaceFaction::Combine, 4, W.Factions);
	W.World.AddRenown(150);
	W.World.ForceWar(ESpaceFaction::Combine, ESpaceFaction::Guild, W.Factions);
	TestTrue(TEXT("the pilot is one of the Combine's lords"), W.World.PlayerLord() && W.World.PlayerLord()->Faction == ESpaceFaction::Combine);
	TArray<FString> News;
	// The Combine takes the Kiln (as if stormed): with no lord of theirs there to claim it, it is the pilot's.
	W.World.ForceFall(FSpaceSystem::Kiln, ESpaceFaction::Combine, W.Factions);
	News.Add(W.World.TakeNews());
	int32 Paid = 0;
	for (int32 Day = 0; Day < 3; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
		W.World.SetPlayer(ESpaceFaction::Combine, 4, W.Factions);
		Paid += W.World.TakePlayerIncome();
	}
	for (const FString& Line : News)
	{
		if (Line.Contains(TEXT("fallen")) || Line.Contains(TEXT("GIVEN")) || Line.Contains(TEXT("given")))
		{
			AddInfo(Line);
		}
	}
	FString Held;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		if (W.World.PlayerLord() && Town.Lord == W.World.PlayerLord()->Id)
		{
			Held += W.World.PlaceName(Town.Place) + TEXT(" ");
		}
	}
	// (It may be lost again in the war: what matters is that it was given, and paid.)
	const bool bGiven = News.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("YOU ARE GIVEN")); });
	TestTrue(FString::Printf(TEXT("their ruler has given them land (holding now: %s)"), Held.IsEmpty() ? TEXT("nothing, lost again") : *Held), bGiven);
	TestTrue(FString::Printf(TEXT("and it pays them (%d cr)"), Paid), Paid > 0);
	// Running it: a heavier tax pays more; the player's money strengthens its garrison and enlarges its works.
	if (W.World.IsPlayers(FSpaceSystem::Kiln))
	{
		const FSpaceSettlement* Kiln = W.World.Settlement(FSpaceSystem::Kiln);
		const int32 Usual = W.World.HolderShare(*Kiln);
		W.World.SetTax(FSpaceSystem::Kiln, 2);
		const int32 Heavy = W.World.HolderShare(*Kiln);
		TestTrue(FString::Printf(TEXT("a heavy tax pays more (%d cr a day against %d)"), Heavy, Usual), Heavy > Usual);
		W.Economy.Pay(30000);
		const double Walls = Kiln->GarrisonMax;
		const double Cuts = Kiln->Works[static_cast<int32>(ESpaceWorks::LumeniteDig)];
		TestTrue(TEXT("the garrison is strengthened"), W.World.Fortify(FSpaceSystem::Kiln, W.Economy) && Kiln->GarrisonMax > Walls);
		TestTrue(TEXT("its lumenite cuts are enlarged"), W.World.Enlarge(FSpaceSystem::Kiln, ESpaceWorks::LumeniteDig, W.Economy)
			&& Kiln->Works[static_cast<int32>(ESpaceWorks::LumeniteDig)] > Cuts);
	}
	// Leaving the realm gives the land back.
	W.World.SetPlayer(ESpaceFaction::None, 0, W.Factions);
	bool bStill = false;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		bStill |= W.World.PlayerLord() && Town.Lord == W.World.PlayerLord()->Id;
	}
	TestFalse(TEXT("and leaving the Combine gives it back"), bStill);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldSwayTest, "SpaceGame.World.Sway", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldSwayTest::RunTest(const FString& Parameters)
{
	// Influence and states, and the player's own freighters.
	FTestWorld W;
	W.Build(31337u);
	W.Economy.Pay(20000);
	TestTrue(TEXT("the player orders freighters"), W.World.BuyFreighters(FSpaceSystem::Station, W.Economy, W.Factions));
	TArray<FString> News;
	int32 Paid = 0;
	for (int32 Day = 0; Day < 6; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
		Paid += W.World.TakePlayerIncome();
	}
	int32 States = 0;
	for (const FSpaceStar& Star : W.World.Stars())
	{
		double Sum = 0.0;
		FString Shares;
		for (int32 Index = 0; Index < static_cast<int32>(ESpaceFaction::Count); ++Index)
		{
			Sum += Star.Sway[Index];
			if (Star.Sway[Index] > 0.05)
			{
				Shares += FString::Printf(TEXT(" %s %.0f%%"), FSpaceFactions::Info(static_cast<ESpaceFaction>(Index)).Short, Star.Sway[Index] * 100.0);
			}
		}
		States += Star.State != ESpaceSystemState::None ? 1 : 0;
		AddInfo(FString::Printf(TEXT("%-8s %-9s controlled by %-12s:%s"), *Star.Name, FSpaceWorld::StateName(Star.State), FSpaceFactions::Info(Star.Controller).Short, *Shares));
		TestTrue(FString::Printf(TEXT("%s's influence adds up (%.2f)"), *Star.Name, Sum), FMath::IsNearlyEqual(Sum, 1.0, 0.01));
	}
	for (const FString& Line : News)
	{
		if (Line.Contains(TEXT("system")) || Line.Contains(TEXT("reaching")) || Line.Contains(TEXT("FREIGHTERS")))
		{
			AddInfo(Line);
		}
	}
	TestTrue(FString::Printf(TEXT("some systems are going through something (%d)"), States), States > 0);
	const FSpaceFleet* Mine = W.World.Fleets().FindByPredicate([](const FSpaceFleet& Each) { return Each.bPlayers; });
	const bool bReady = News.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("YOUR FREIGHTERS ARE READY")); });
	const bool bLost = News.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("YOUR FREIGHTERS (")) && Line.Contains(TEXT("LOST")); });
	TestTrue(TEXT("the player's freighters were built"), bReady);
	// (They may be caught by raiders like anyone's: then the player is told. Otherwise they trade and send money home.)
	TestTrue(FString::Printf(TEXT("they trade and send the player money (%d cr, %d t sold), or the player is told they were lost (%s)"), Paid, Mine ? Mine->Sold : 0,
		bLost ? TEXT("lost") : TEXT("not lost")), Paid > 0 || bLost);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldUndergroundTest, "SpaceGame.World.Underground", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldUndergroundTest::RunTest(const FString& Parameters)
{
	// The people and the underground: an occupied world's anger, a movement born of it, the security's arrests and
	// informers, a rising; a member world leaving its government; and the player's own part in it.
	FTestWorld W;
	W.Build(4242u);
	const auto Named = [&W](const TCHAR* Name)
	{
		for (const FSpaceSettlement& Town : W.World.Settlements())
		{
			if (W.World.PlaceName(Town.Place) == Name)
			{
				return Town.Place;
			}
		}
		return -1;
	};
	const auto Slot = [](const int32 N) { return static_cast<ESpaceFaction>(static_cast<int32>(ESpaceFaction::FirstGenerated) + N); };
	double Mean = 0.0;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		Mean += Town.Unrest / W.World.Settlements().Num();
	}
	TestTrue(FString::Printf(TEXT("at the start most people are not up in arms (mean unrest %.0f)"), Mean), Mean < 45.0);
	TArray<FString> News;
	const auto Days = [&W, &News](const int32 Count, const TFunction<void()>& Each)
	{
		for (int32 Day = 0; Day < Count; ++Day)
		{
			if (Each)
			{
				Each();
			}
			W.World.RunUnderground(W.Economy, W.Factions);
			const FString Said = W.World.TakeNews();
			if (!Said.IsEmpty())
			{
				News.Add(FString::Printf(TEXT("underground day %d: %s"), Day, *Said));
			}
		}
	};

	// Vesta, a member world, taken by the Tarsis Free State: occupation, and its people's anger.
	const int32 Vesta = Named(TEXT("VESTA"));
	const ESpaceFaction Tarsis = Slot(6);
	TestTrue(TEXT("Vesta is there"), Vesta >= 0);
	W.World.ForceFall(Vesta, Tarsis, W.Factions);
	const double Before = W.World.Settlement(Vesta)->Unrest;
	Days(10, nullptr);
	const FSpaceSettlement* Town = W.World.Settlement(Vesta);
	AddInfo(FString::Printf(TEXT("Vesta under Tarsis: unrest %.0f (was %.0f), cells %.1f, watch %.0f, %d held"), Town->Unrest, Before, Town->Cells, Town->Watch, Town->Held));
	TestTrue(FString::Printf(TEXT("occupied, Vesta's people grow angry (%.0f to %.0f)"), Before, Town->Unrest), Town->Unrest > Before + 15.0);
	AddInfo(FString::Printf(TEXT("after ten days of occupation: an underground of %.1f, %d held"), Town->Cells, Town->Held));
	// Pushed to the edge, with a thin garrison: a movement, and its rising.
	Days(20, [&W, Vesta]() { if (W.Factions.Owner(Vesta) != ESpaceFaction::None && W.World.Settlement(Vesta)->Cells < 3.0 && W.World.Risings() == 0) { W.World.ForceUnrest(Vesta, 85.0, 3.5, 2.0); } });
	const FSpaceMovement* Front = W.World.Movements().FindByPredicate([Tarsis](const FSpaceMovement& Each) { return Each.Against == Tarsis; });
	TestTrue(TEXT("a movement against the occupiers is founded"), Front != nullptr);
	if (Front)
	{
		const FSpaceLord* Leader = W.World.Lord(Front->Leader);
		AddInfo(FString::Printf(TEXT("%s (%s), for %s: led by %s; %d risings, %d sabotage, %d arrested, %d cr, %d t of arms"), *Front->Name, *Front->Short, *Front->Cause,
			Leader ? *Leader->Name : TEXT("nobody"), Front->Risings, Front->Sabotage, Front->Arrested, Front->Funds, Front->Arms));
		TestTrue(TEXT("it has a banner of its own"), Front->Faction < ESpaceFaction::Count && FSpaceFactions::Exists(Front->Faction));
		TestTrue(TEXT("and a leader"), Leader != nullptr);
		TestTrue(FString::Printf(TEXT("Vesta rises and is the movement's (%s holds it)"), FSpaceFactions::Info(W.Factions.Owner(Vesta)).Short), W.Factions.Owner(Vesta) == Front->Faction);
		TestTrue(TEXT("and the movement is at war with the occupier"), W.Factions.AtWar(Front->Faction, Tarsis));
	}
	TestTrue(FString::Printf(TEXT("the security makes arrests (%d)"), W.World.Arrests()), W.World.Arrests() > 0);
	int32 Informers = 0;
	for (const FSpaceAgent& Agent : W.World.Agents())
	{
		Informers += Agent.Kind == FSpaceAgent::EKind::Informer ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("%d agents at work, %d of them informers"), W.World.Agents().Num(), Informers));

	// Kessing, a member world, its people furious with the Commonwealth's tribute: it leaves.
	const ESpaceFaction Kessing = Slot(0);
	Days(60, [&W, Kessing]()
	{
		for (const FSpaceSettlement& Each : W.World.Settlements())
		{
			if (W.Factions.Owner(Each.Place) == Kessing && W.World.Secessions() == 0)
			{
				W.World.ForceUnrest(Each.Place, 92.0, 0.0);
			}
		}
	});
	TestTrue(FString::Printf(TEXT("Kessing leaves the Commonwealth (%d secessions)"), W.World.Secessions()), W.World.Secessions() > 0 && W.World.Realm(Kessing).Liege == ESpaceFaction::None);
	TestTrue(TEXT("and the Commonwealth makes war on it"), W.Factions.AtWar(ESpaceFaction::Commonwealth, Kessing));

	// The player: a contact somewhere, a movement of their own where people are angry enough.
	W.Economy.Pay(20000);
	W.World.AddRenown(80);
	const int32 Forge = Named(TEXT("CASTOR FORGE"));
	TestTrue(TEXT("Castor Forge is there"), Forge >= 0);
	TestEqual(TEXT("a contact is hired at Castor Forge"), W.World.HireContact(Forge, W.Economy), FString());
	TestTrue(TEXT("and the player sees its underground"), W.World.PlayerSees(Forge));
	W.World.ForceUnrest(Forge, 30.0, 0.0);
	TestTrue(TEXT("a movement cannot be raised among people who are content enough"), !W.World.FoundMovement(Forge, TEXT("The Forge Hands"), W.Economy, W.Factions).IsEmpty());
	W.World.ForceUnrest(Forge, 70.0, 1.0);
	TestEqual(TEXT("among angry ones it can"), W.World.FoundMovement(Forge, TEXT("The Forge Hands"), W.Economy, W.Factions), FString());
	const FSpaceMovement* Mine = W.World.Movements().FindByPredicate([](const FSpaceMovement& Each) { return Each.bPlayerLeads; });
	TestTrue(TEXT("the player leads it"), Mine && Mine->Name == TEXT("The Forge Hands"));
	const int32 LedId = Mine ? Mine->Id : -1; // (the movements may move in memory as more are founded)
	if (Mine)
	{
		const int32 MineId = Mine->Id;
		TestTrue(TEXT("a rising called too soon is refused"), !W.World.CallRising(MineId, Forge, W.Factions).IsEmpty());
		TestEqual(TEXT("the player funds the cells"), W.World.FundCells(MineId, Forge, 10000, W.Economy), FString());
		W.World.ForceUnrest(Forge, 75.0, 12.0, 4.0);
		TestEqual(TEXT("and calls the rising"), W.World.CallRising(MineId, Forge, W.Factions), FString());
		TestTrue(TEXT("Castor Forge is the player's movement's"), W.Factions.Owner(Forge) == W.World.Movement(MineId)->Faction);
	}

	// The security's eye on the player: wanted at 70, and in time they stop hunting.
	const ESpaceFaction Commonwealth = ESpaceFaction::Commonwealth;
	W.World.ForceSuspicion(Commonwealth, 75.0, W.Factions);
	TestTrue(TEXT("suspected enough, the player is wanted"), W.World.IsWantedBy(Commonwealth));
	TestTrue(TEXT("and the Commonwealth thinks the worse of them"), W.Factions.Standing(Commonwealth) < 0);
	Days(45, nullptr);
	TestTrue(FString::Printf(TEXT("in time they stop hunting (%.0f)"), W.World.SuspicionOf(Commonwealth)), !W.World.IsWantedBy(Commonwealth));
	// A bribe at Aurum: the watch eases (unless the officer reports it).
	const int32 Aurum = Named(TEXT("AURUM PRIME"));
	W.World.ForceUnrest(Aurum, 50.0, 0.5);
	Days(3, nullptr);
	const double WatchBefore = W.World.Settlement(Aurum)->Watch;
	const FString Bribed = W.World.BribeSecurity(Aurum, W.Economy, W.Factions);
	AddInfo(FString::Printf(TEXT("a bribe at Aurum (watch %.0f, %d cr): %s; watch now %.0f"), WatchBefore, W.World.BribePrice(Aurum), Bribed.IsEmpty() ? TEXT("taken") : *Bribed,
		W.World.Settlement(Aurum)->Watch));
	TestTrue(TEXT("a bribe taken eases the watch, or is reported"), Bribed.IsEmpty() ? W.World.Settlement(Aurum)->Watch < WatchBefore : !Bribed.IsEmpty());
	if (LedId >= 0)
	{
		const FString Hunt = W.World.RootOutInformers(LedId, W.Factions);
		AddInfo(FString::Printf(TEXT("the player's movement looks for informers: %s"), Hunt.IsEmpty() ? TEXT("found some") : *Hunt));
	}

	// Kept and read back.
	const TSharedRef<FJsonObject> Kept = W.World.Save();
	FTestWorld Again;
	Again.Build(4242u);
	Again.World.Load(Kept);
	TestEqual(TEXT("the movements are kept"), Again.World.Movements().Num(), W.World.Movements().Num());
	TestTrue(TEXT("what the security suspects is kept"), FMath::IsNearlyEqual(Again.World.SuspicionOf(Commonwealth), W.World.SuspicionOf(Commonwealth), 0.01));
	TestEqual(TEXT("the agents are kept"), Again.World.Agents().Num(), W.World.Agents().Num());
	TestTrue(TEXT("Kessing is still its own"), Again.World.Realm(Kessing).Liege == ESpaceFaction::None);
	TestTrue(TEXT("Vesta's mood is kept"), FMath::IsNearlyEqual(Again.World.Settlement(Vesta)->Unrest, W.World.Settlement(Vesta)->Unrest, 0.01));
	for (int32 Index = 0; Index < News.Num() && Index < 120; ++Index)
	{
		AddInfo(News[Index]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldCompanyTest, "SpaceGame.World.Company", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldCompanyTest::RunTest(const FString& Parameters)
{
	// The player's company: chartered, funded, building a smelter at a forge with the owners' leave and an outpost by a
	// field of the Verge, both built as their materials come in; paid for what they make; kept through a save.
	FTestWorld W;
	W.Build(5150u);
	W.Economy.Pay(330000);
	TestTrue(TEXT("no company to begin with"), W.World.PlayerCorporation() == ESpaceFaction::None);
	TestTrue(TEXT("nothing is built without one"), !W.World.BuildWorks(FSpaceSystem::Anchorage, ESpaceWorks::Smelter, W.Economy, W.Factions).IsEmpty());
	TestEqual(TEXT("a company is chartered"), W.World.Charter(TEXT("Stecklov Haulage"), W.Economy, W.Factions), FString());
	const ESpaceFaction Corp = W.World.PlayerCorporation();
	TestTrue(TEXT("it is a power of its own"), Corp < ESpaceFaction::Count && FSpaceFactions::Exists(Corp) && W.World.Realm(Corp).Kind == ESpacePolity::Corporation);
	TestEqual(TEXT("money is put into it"), W.World.CompanyDeposit(300000, W.Economy), FString());
	TestEqual(TEXT("its treasury holds it"), W.World.Realm(Corp).Treasury, 300000);
	// A smelter at a place of the galaxy whose owners know the player; refused where they do not.
	int32 Forge = -1;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		if (W.World.PlaceName(Town.Place) == TEXT("CASTOR FORGE"))
		{
			Forge = Town.Place;
		}
	}
	const ESpaceFaction Owner = W.Factions.Owner(Forge);
	TestTrue(FString::Printf(TEXT("refused leave by strangers (\"%s\")"), *W.World.MayBuildAt(Forge, W.Factions)), !W.World.MayBuildAt(Forge, W.Factions).IsEmpty());
	W.Factions.Adjust(Owner, 30.0, TEXT("for the check"));
	// (Whatever pays best there now of what has its inputs there.)
	ESpaceWorks Best = ESpaceWorks::Wells;
	for (int32 Kind = 0; Kind < static_cast<int32>(ESpaceWorks::Count); ++Kind)
	{
		const ESpaceWorks Which = static_cast<ESpaceWorks>(Kind);
		const bool bFed = W.World.WorksInputsThere(Forge, Which, W.Economy);
		AddInfo(FString::Printf(TEXT("%s at Castor Forge: %.0f cr a tonne over its inputs%s"), FSpaceWorld::WorksInfo(Which).Name, W.World.WorksMargin(Forge, Which, W.Economy),
			bFed ? TEXT("") : TEXT(" (would stand idle)")));
		Best = bFed && W.World.WorksMargin(Forge, Which, W.Economy) > W.World.WorksMargin(Forge, Best, W.Economy) ? Which : Best;
	}
	const double SmeltersBefore = W.World.Settlement(Forge)->Works[static_cast<int32>(Best)];
	TestEqual(FString::Printf(TEXT("given leave, %s are begun at Castor Forge"), FSpaceWorld::WorksInfo(Best).Name), W.World.BuildWorks(Forge, Best, W.Economy, W.Factions), FString());
	// An outpost by a field of another system, its materials bought where the player is known.
	for (int32 Index = static_cast<int32>(ESpaceFaction::FirstGenerated); Index < static_cast<int32>(ESpaceFaction::Count); ++Index)
	{
		if (FSpaceFactions::Exists(static_cast<ESpaceFaction>(Index)))
		{
			W.Factions.Adjust(static_cast<ESpaceFaction>(Index), 30.0, TEXT("for the check"));
		}
	}
	int32 Rocks = -1;
	FString OutpostWhy = TEXT("no field beyond Helion");
	for (const FSpaceField& Each : W.World.Fields())
	{
		if (Each.Star != W.World.HomeStar() && Rocks < 0)
		{
			OutpostWhy = W.World.FoundOutpost(Each.Place, ESpaceTownKind::Mining, W.Economy, W.Factions);
			Rocks = OutpostWhy.IsEmpty() ? Each.Place : -1;
		}
	}
	TestTrue(FString::Printf(TEXT("an outpost is begun by a field beyond Helion (%s)"), *OutpostWhy), Rocks >= 0);
	AddInfo(FString::Printf(TEXT("an outpost by %s: %s"), *W.World.PlaceName(Rocks), OutpostWhy.IsEmpty() ? TEXT("begun") : *OutpostWhy));
	TestEqual(TEXT("two things are being built"), W.World.Projects().Num(), OutpostWhy.IsEmpty() ? 2 : 1);
	TArray<FString> News;
	for (int32 Day = 0; Day < 6; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
		for (const FSpaceProject& Each : W.World.Projects())
		{
			double Left = 0.0;
			for (const double Tonnes : Each.Need)
			{
				Left += Tonnes;
			}
			AddInfo(FString::Printf(TEXT("day %d: %s, %.0f h of work and %.0f t of materials to go"), W.Economy.Day(), *Each.Name, Each.Hours, Left));
		}
	}
	const FSpaceHolding* Smelter = W.World.Holdings().FindByPredicate([Forge](const FSpaceHolding& Each) { return Each.Place == Forge; });
	TestTrue(TEXT("the works are built and the company's"), Smelter != nullptr);
	TestTrue(TEXT("the forge has more of them"), W.World.Settlement(Forge)->Works[static_cast<int32>(Best)] > SmeltersBefore);
	if (Smelter)
	{
		AddInfo(FString::Printf(TEXT("the works made the company %d cr yesterday, %d in all"), Smelter->Yesterday, Smelter->Earned));
		TestTrue(TEXT("and it earns"), Smelter->Earned > 0);
	}
	const FSpaceSettlement* Mine = nullptr;
	for (const FSpaceSettlement& Town : W.World.Settlements())
	{
		Mine = W.Factions.Owner(Town.Place) == Corp ? &Town : Mine;
	}
	if (OutpostWhy.IsEmpty())
	{
		TestTrue(TEXT("the outpost is open, the company's own"), Mine != nullptr);
	}
	for (int32 Index = 0; Index < News.Num() && Index < 60; ++Index)
	{
		if (News[Index].Contains(TEXT("Stecklov")))
		{
			AddInfo(News[Index]);
		}
	}
	// Kept and read back, outpost and all.
	const TSharedRef<FJsonObject> Kept = W.World.Save();
	FTestWorld Again;
	Again.Build(5150u);
	Again.World.Load(Kept, &Again.Factions);
	TestTrue(TEXT("the company is kept"), Again.World.PlayerCorporation() == Corp);
	TestEqual(TEXT("its holdings are kept"), Again.World.Holdings().Num(), W.World.Holdings().Num());
	TestEqual(TEXT("its places are kept"), Again.World.Settlements().Num(), W.World.Settlements().Num());
	if (Mine)
	{
		// The outpost's market comes back too, with what was in it.
		const FString Books = W.Economy.Save();
		for (const int32 Place : Again.World.FoundedMarkets(Again.Economy))
		{
			Again.Economy.LoadStocksOf(Books, Place);
		}
		TestTrue(TEXT("the outpost's market is made again"), Again.Economy.MarketAt(Mine->Place) != nullptr);
		const ESpaceGood Ore = ESpaceGood::Ferrite;
		const FSpaceStock* Then = W.Economy.StockAt(Mine->Place, Ore);
		const FSpaceStock* Now = Again.Economy.StockAt(Mine->Place, Ore);
		TestTrue(TEXT("with what it had"), Then && Now && FMath::Abs(Then->Stock - Now->Stock) < 0.01);
	}
	AddInfo(FString::Printf(TEXT("the company's treasury after a week: %d cr"), W.World.Realm(Corp).Treasury));
	TestEqual(TEXT("its money comes out again"), W.World.CompanyWithdraw(1000, W.Economy), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceShipKeepTest, "SpaceGame.World.Keep", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceShipKeepTest::RunTest(const FString& Parameters)
{
	// The crew's keep and the ports' searches: crew fed from the hold stay content; unfed they sour and leave. Arms in
	// the hold at a port of a government whose security does not trust the pilot are found, taken, and fined.
	FTestWorld W;
	W.Build(8080u);
	W.Economy.Pay(50000);
	W.Economy.Hold().CapacityKg = 16000.0; // (as the ship's hold would be)
	int32 Hired = 0;
	TArray<FString> Names;
	for (const FSpaceCrew* Each : W.Economy.ForHire(FSpaceSystem::Station))
	{
		Names.Add(Each->Name);
	}
	for (const FString& Name : Names)
	{
		Hired += Hired < 2 && W.Economy.Hire(FSpaceSystem::Station, Name) ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("two crew are hired (%d)"), Hired), Hired == 2);
	const int32 Food = SpaceItems::OfGood(static_cast<int32>(ESpaceGood::Produce));
	const int32 Water = SpaceItems::OfGood(static_cast<int32>(ESpaceGood::Water));
	W.Economy.Hold().Add(Food, 4);
	W.Economy.Hold().Add(Water, 4);
	TestTrue(FString::Printf(TEXT("the hold keeps them some days (%.0f)"), W.Economy.StoresDays()), W.Economy.StoresDays() >= 9.0);
	TArray<FString> News;
	for (int32 Day = 0; Day < 4; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
	}
	TestTrue(TEXT("fed, they are still aboard"), W.Economy.Crew().Num() == 2);
	TestTrue(FString::Printf(TEXT("and content (%.0f)"), W.Economy.Crew().Num() > 0 ? W.Economy.Crew()[0].Morale : 0.0), W.Economy.Crew().Num() > 0 && W.Economy.Crew()[0].Morale >= 60.0);
	W.Economy.Hold().Remove(Food, 100);
	W.Economy.Hold().Remove(Water, 100);
	for (int32 Day = 0; Day < 8 && W.Economy.Crew().Num() > 0; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
		AddInfo(FString::Printf(TEXT("day %d unfed: %d aboard%s"), W.Economy.Day(), W.Economy.Crew().Num(),
			W.Economy.Crew().Num() > 0 ? *FString::Printf(TEXT(", morale %.0f"), W.Economy.Crew()[0].Morale) : TEXT("")));
	}
	TestTrue(TEXT("unfed for a week, they leave"), W.Economy.Crew().Num() == 0);
	// Arms in the hold at the Concord's station, the pilot not trusted there.
	W.Economy.Hold().Add(SpaceItems::OfGood(static_cast<int32>(ESpaceGood::Ordnance)), 5);
	TestTrue(TEXT("arms are contraband at the station"), W.World.IsContraband(FSpaceSystem::Station, ESpaceGood::Ordnance, W.Factions));
	FString Said;
	for (int32 Try = 0; Try < 40 && Said.IsEmpty(); ++Try)
	{
		Said = W.World.Customs(FSpaceSystem::Station, W.Economy, W.Factions);
	}
	AddInfo(Said);
	TestTrue(TEXT("in time the hold is searched and the arms are taken"), !Said.IsEmpty() && W.Economy.Held(ESpaceGood::Ordnance) == 0);
	TestTrue(TEXT("and the pilot is suspected"), W.World.SuspicionOf(W.Factions.Owner(FSpaceSystem::Station)) > 0.0);
	TestTrue(TEXT("arms are not contraband at the Guild's Anchorage"), !W.World.IsContraband(FSpaceSystem::Anchorage, ESpaceGood::Ordnance, W.Factions));
	// Coming in to the station running dark: fined, and looked at harder.
	W.Economy.Pay(1000);
	const int32 Before = W.Economy.Credits();
	const double Suspected = W.World.SuspicionOf(W.Factions.Owner(FSpaceSystem::Station));
	const FString Dark = W.World.Customs(FSpaceSystem::Station, W.Economy, W.Factions, true);
	AddInfo(Dark);
	TestTrue(TEXT("coming in dark costs a fine"), Dark.Contains(TEXT("DARK")) && W.Economy.Credits() == Before - 200);
	TestTrue(TEXT("and makes them wonder"), W.World.SuspicionOf(W.Factions.Owner(FSpaceSystem::Station)) > Suspected);
	// What befalls places: a month of it.
	for (int32 Day = 0; Day < 30; ++Day)
	{
		W.World.RunEvents(W.Economy, W.Factions);
	}
	const FString Said2 = W.World.TakeNews();
	AddInfo(Said2.Left(1500));
	TestTrue(FString::Printf(TEXT("in a month there are outbreaks (%d)"), W.World.Outbreaks()), W.World.Outbreaks() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldIndustrialShortageTest, "SpaceGame.World.IndustrialShortage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldIndustrialShortageTest::RunTest(const FString& Parameters)
{
	// A town short of machinery, not only food or fuel, posts a paid supply
	// contract from the simulated shortage. Taking and delivering it pays
	// the pilot and puts the parts into the town's stores.
	FTestWorld W;
	W.Build(13579u);
	const int32 Place = FSpaceSystem::Station;
	const ESpaceGood Good = ESpaceGood::Machinery;
	FSpaceStock* Stores = W.World.StoresOf(W.Economy, Place, Good);
	if (!TestTrue(TEXT("the station keeps machinery stores"), Stores != nullptr))
	{
		return true;
	}
	Stores->Stock = 0.0;
	W.World.ForceShortage(Place, Good, 0.8);
	W.World.PostWorkNow(W.Economy, W.Factions);
	const FSpaceJob* Posted = nullptr;
	for (const FSpaceJob* Each : W.Economy.Board(Place))
	{
		Posted = Each->WorldKey == 100000 + Place * 32 + static_cast<int32>(Good) ? Each : Posted;
	}
	if (!TestTrue(TEXT("an industrial shortage posts supply work"), Posted != nullptr))
	{
		return true;
	}
	TestTrue(TEXT("the contract asks for the short good"), Posted->Kind == FSpaceJob::EKind::Supply && Posted->Good == Good && Posted->Tonnes > 0 && Posted->Reward > 0);
	AddInfo(FString::Printf(TEXT("posted: %s, %d cr: %s"), *Posted->Title, Posted->Reward, *Posted->Text));
	const int32 JobId = Posted->Id;
	const int32 Tonnes = Posted->Tonnes;
	W.Economy.SetHoldKg(1.0e6);
	TestTrue(TEXT("the shortage contract is taken"), W.Economy.Take(JobId));
	W.Economy.Load(Good, Tonnes);
	const int32 Before = W.Economy.Credits();
	AddInfo(W.Economy.Arrive(Place));
	for (const FSpaceJobResult& Result : W.Economy.TakeResults())
	{
		W.World.SupplyDelivered(Result, W.Economy);
	}
	TestTrue(FString::Printf(TEXT("delivered, the pilot is paid (%d cr)"), W.Economy.Credits() - Before), W.Economy.Credits() > Before);
	Stores = W.World.StoresOf(W.Economy, Place, Good);
	TestTrue(FString::Printf(TEXT("and the machinery is in store (%.0f t)"), Stores ? Stores->Stock : 0.0), Stores && Stores->Stock >= Tonnes - 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldSlipsTest, "SpaceGame.World.Slips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldSlipsTest::RunTest(const FString& Parameters)
{
	// Ships on order at a yard, held up for want of a component: the yard posts work for it (with the player in its
	// system), the parts are brought in, they go into the yard's stores, and the slips move again.
	FTestWorld W;
	W.Build(2468u);
	TArray<FString> News;
	const FSpaceOrder* Order = nullptr;
	int32 Good = -1;
	for (int32 Day = 0; Day < 6 && !Order; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
		for (const FSpaceOrder& Each : W.World.Orders())
		{
			for (const ESpaceGood Part : {ESpaceGood::Plating, ESpaceGood::Ordnance, ESpaceGood::Electronics, ESpaceGood::Alloys})
			{
				if (!Order && Each.Need[static_cast<int32>(Part)] >= 3.0)
				{
					Order = &Each;
					Good = static_cast<int32>(Part);
				}
			}
		}
	}
	if (!TestTrue(TEXT("ships are on order, waiting on parts"), Order != nullptr))
	{
		return true;
	}
	const int32 OrderId = Order->Id;
	const int32 Yard = Order->Yard;
	const FSpaceSettlement* Where = W.World.Settlement(Yard);
	AddInfo(FString::Printf(TEXT("%s for the %s at %s, %.0f t of %s still to go in"), FSpaceWorld::ClassName(Order->Class), FSpaceFactions::Info(Order->Buyer).Short, *W.World.PlaceName(Yard),
		Order->Need[Good], FSpaceEconomy::Good(static_cast<ESpaceGood>(Good)).Name));
	// The player in that yard's system, and its stores of that part run dry.
	W.World.SetLocal(Where->Star, TMap<int32, planet::Vec3d>(), TMap<int32, planet::Vec3d>());
	FSpaceStock* Stores = W.World.StoresOf(W.Economy, Yard, static_cast<ESpaceGood>(Good));
	if (!TestTrue(TEXT("the yard keeps stores of it"), Stores != nullptr))
	{
		return true;
	}
	Stores->Stock = 0.0;
	W.World.PostWorkNow(W.Economy, W.Factions);
	const FSpaceJob* Posted = nullptr;
	for (const FSpaceJob* Each : W.Economy.Board(Yard))
	{
		Posted = Each->WorldKey == 600000 + OrderId * 32 + Good ? Each : Posted;
	}
	if (!TestTrue(TEXT("the yard posts work for the part"), Posted != nullptr))
	{
		return true;
	}
	AddInfo(FString::Printf(TEXT("posted: %s, %d cr: %s"), *Posted->Title, Posted->Reward, *Posted->Text));
	const int32 JobId = Posted->Id;
	const int32 Tonnes = Posted->Tonnes;
	// Taken, the parts loaded, and brought in.
	W.Economy.SetHoldKg(1.0e6);
	TestTrue(TEXT("the work is taken"), W.Economy.Take(JobId));
	W.Economy.Load(static_cast<ESpaceGood>(Good), Tonnes);
	const int32 Before = W.Economy.Credits();
	AddInfo(W.Economy.Arrive(Yard));
	for (const FSpaceJobResult& Result : W.Economy.TakeResults())
	{
		W.World.SupplyDelivered(Result, W.Economy);
	}
	TestTrue(FString::Printf(TEXT("delivered, the pilot is paid (%d cr)"), W.Economy.Credits() - Before), W.Economy.Credits() > Before);
	Stores = W.World.StoresOf(W.Economy, Yard, static_cast<ESpaceGood>(Good));
	TestTrue(FString::Printf(TEXT("and the parts are in the yard's stores (%.0f t)"), Stores ? Stores->Stock : 0.0), Stores && Stores->Stock >= Tonnes - 0.5);
	// The slips move again.
	const FSpaceOrder* Same = W.World.Orders().FindByPredicate([OrderId](const FSpaceOrder& Each) { return Each.Id == OrderId; });
	const double Waiting = Same ? Same->Need[Good] : 0.0;
	W.Run(FSpaceWorld::HourSeconds * 4.0, News);
	Same = W.World.Orders().FindByPredicate([OrderId](const FSpaceOrder& Each) { return Each.Id == OrderId; });
	TestTrue(FString::Printf(TEXT("the slips move again (%.1f t still wanted, from %.1f)"), Same ? Same->Need[Good] : 0.0, Waiting), !Same || Same->Need[Good] < Waiting);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldHousesTest, "SpaceGame.World.Houses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldHousesTest::RunTest(const FString& Parameters)
{
	// A ruler's feast; the pilot there courts one of the guests twice, is in good standing with their realm and of some
	// renown, asks them to marry, and is accepted (a dowry); kept and read back, still married. And a month of the world
	// left to itself: feasts held, and marriages made at them.
	FTestWorld W;
	W.Build(1357u);
	TArray<FString> News;
	W.Run(FSpaceEconomy::DaySeconds, News);
	ESpaceFaction Host = ESpaceFaction::None;
	for (const ESpaceFaction Which : {ESpaceFaction::Concord, ESpaceFaction::Combine, ESpaceFaction::Guild, ESpaceFaction::Freeholders})
	{
		if (Host == ESpaceFaction::None && W.World.HoldFeast(Which, W.Factions))
		{
			Host = Which;
		}
	}
	if (!TestTrue(TEXT("a ruler holds a feast"), Host != ESpaceFaction::None && W.World.FeastsNow().Num() > 0))
	{
		return true;
	}
	const FSpaceFeast Feast = W.World.FeastsNow()[0];
	AddInfo(FString::Printf(TEXT("the %s's feast at %s, %d guests"), FSpaceFactions::Info(Feast.Host).Short, *W.World.PlaceName(Feast.Place), Feast.Guests.Num()));
	// What people there say of it.
	bool bTold = false;
	for (const TPair<FString, FString>& Line : W.World.TalkOf(Feast.Place, W.Factions, false))
	{
		AddInfo(FString::Printf(TEXT("  at %s they say: %s"), *W.World.PlaceName(Feast.Place), *Line.Key));
		bTold |= Line.Key.Contains(TEXT("feasting here"));
	}
	TestTrue(TEXT("people there speak of the feast"), bTold);
	int32 Suitor = -1;
	for (const int32 Id : Feast.Guests)
	{
		const FSpaceLord* Who = W.World.Lord(Id);
		Suitor = Suitor < 0 && Who && !Who->bRuler && Who->Spouse == -1 ? Id : Suitor;
	}
	if (!TestTrue(TEXT("an unmarried guest"), Suitor > 0))
	{
		return true;
	}
	const ESpaceFaction Theirs = W.World.Lord(Suitor)->Faction;
	TestTrue(TEXT("away from the feast, courting is refused"), !W.World.Court(Suitor, W.Factions).IsEmpty());
	W.World.SetPlayerPort(Feast.Place);
	TestEqual(TEXT("at the feast, they are courted"), W.World.Court(Suitor, W.Factions), FString());
	TestTrue(TEXT("but only once a day"), !W.World.Court(Suitor, W.Factions).IsEmpty());
	W.Run(FSpaceEconomy::DaySeconds, News);
	TestEqual(TEXT("and again the next day"), W.World.Court(Suitor, W.Factions), FString());
	TestTrue(TEXT("unknown, the pilot cannot ask yet"), !W.World.CannotPropose(Suitor, W.Factions).IsEmpty());
	// Known, liked by their realm, and well thought of (gifts).
	W.World.AddRenown(200);
	W.Factions.Adjust(Theirs, 50.0, TEXT("work done"));
	W.Economy.Pay(40000);
	for (int32 Gift = 0; Gift < 8 && W.World.Lord(Suitor)->Opinion < 50.0; ++Gift)
	{
		W.World.GiveGift(Suitor, 5000, W.Economy);
	}
	AddInfo(FString::Printf(TEXT("%s thinks %+.0f of the pilot, courted %d times: %s"), *W.World.Lord(Suitor)->Name, W.World.Lord(Suitor)->Opinion, W.World.TimesCourted(Suitor),
		*W.World.CannotPropose(Suitor, W.Factions)));
	const int32 Before = W.Economy.Credits();
	TestEqual(TEXT("asked, they say yes"), W.World.Propose(Suitor, W.Economy, W.Factions), FString());
	TestEqual(TEXT("the pilot is married to them"), W.World.PlayerSpouseId(), Suitor);
	TestTrue(FString::Printf(TEXT("with a dowry (%d cr)"), W.Economy.Credits() - Before), W.Economy.Credits() > Before);
	TestTrue(TEXT("and cannot marry again"), !W.World.CannotPropose(Feast.Guests[0] == Suitor && Feast.Guests.Num() > 1 ? Feast.Guests[1] : Feast.Guests[0], W.Factions).IsEmpty());
	// Kept and read back.
	const TSharedRef<FJsonObject> Kept = W.World.Save();
	FTestWorld Again;
	Again.Build(1357u);
	Again.World.Load(Kept, &Again.Factions);
	TestEqual(TEXT("kept and read back, still married"), Again.World.PlayerSpouseId(), Suitor);
	TestTrue(TEXT("their side of it too"), Again.World.Lord(Suitor) && Again.World.Lord(Suitor)->Spouse != -1);
	// A month of the world.
	for (int32 Day = 0; Day < 30; ++Day)
	{
		W.Run(FSpaceEconomy::DaySeconds, News);
	}
	AddInfo(FString::Printf(TEXT("in a month: %d feasts held, %d marriages made"), W.World.FeastsHeld(), W.World.Marriages()));
	for (const FString& Line : News)
	{
		if (Line.Contains(TEXT("feast")) || Line.Contains(TEXT("married")))
		{
			AddInfo(Line.Left(300));
		}
	}
	TestTrue(TEXT("feasts are held"), W.World.FeastsHeld() > 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpaceWorldHostTest, "SpaceGame.World.Host", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpaceWorldHostTest::RunTest(const FString& Parameters)
{
	// A pilot sworn to the Combine, of rank and talked of, raises a host of their own and sends it against the Guild's
	// Anchorage; a lord is courted with a gift and asked what they know; and the host is stood down.
	FTestWorld W;
	W.Build(4321u);
	W.World.SetPlayer(ESpaceFaction::Combine, 4, W.Factions);
	TestTrue(TEXT("no host without renown"), !W.World.RaisePlayerHost(W.Factions).IsEmpty());
	W.World.AddRenown(200);
	W.World.ForceWar(ESpaceFaction::Combine, ESpaceFaction::Guild, W.Factions);
	const FString Raised = W.World.RaisePlayerHost(W.Factions);
	AddInfo(FString::Printf(TEXT("raising a host: %s"), Raised.IsEmpty() ? TEXT("done") : *Raised));
	TestTrue(TEXT("the pilot raises a host"), Raised.IsEmpty() && W.World.PlayerHost() != nullptr);
	TestEqual(TEXT("and sends it against the Anchorage"), W.World.SendPlayerHost(FSpaceSystem::Anchorage, W.Factions), FString());
	TArray<FString> News;
	bool bThere = false;
	for (int32 Hour = 0; Hour < 36 && !bThere && W.World.PlayerHost(); ++Hour)
	{
		W.Run(FSpaceWorld::HourSeconds, News);
		const FSpaceFleet* Host = W.World.PlayerHost();
		bThere = Host && ((Host->At == FSpaceSystem::Anchorage && Host->State == FSpaceFleet::EState::Besieging) || W.Factions.Owner(FSpaceSystem::Anchorage) == ESpaceFaction::Combine);
		if (Host && Hour % 3 == 0)
		{
			AddInfo(FString::Printf(TEXT("hour %d: the host, %d ships, state %d, at %s, from %s to %s, goal %s"), Hour, Host->Ships, static_cast<int32>(Host->State), *W.World.PlaceName(Host->At),
				*W.World.PlaceName(Host->From), *W.World.PlaceName(Host->To), *W.World.PlaceName(Host->Goal)));
		}
		else if (!Host)
		{
			AddInfo(FString::Printf(TEXT("hour %d: no host"), Hour));
		}
	}
	// (It may meet the Guild's own host on the way and fight it there: that is the war too.)
	const bool bFought = News.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("Your host")); });
	TestTrue(TEXT("the host goes there and lays siege, or fights on the way"), bThere || bFought);
	// A Guild lord courted.
	const FSpaceLord* Theirs = W.World.Lords().FindByPredicate([](const FSpaceLord& Each) { return Each.Faction == ESpaceFaction::Guild && !Each.bRuler; });
	if (Theirs)
	{
		const int32 Id = Theirs->Id;
		const double Before = Theirs->Opinion;
		W.Economy.Pay(20000);
		TestEqual(TEXT("a gift is taken"), W.World.GiveGift(Id, 5000, W.Economy), FString());
		TestTrue(FString::Printf(TEXT("and they think the better of the pilot (%.0f to %.0f)"), Before, W.World.Lord(Id)->Opinion), W.World.Lord(Id)->Opinion > Before);
		const FString Told = W.World.AskWhatTheyKnow(Id, W.Factions);
		AddInfo(FString::Printf(TEXT("asked what they know: %s"), Told.IsEmpty() ? TEXT("told") : *Told));
	}
	if (W.World.PlayerHost())
	{
		TestEqual(TEXT("the host is stood down"), W.World.StandDownPlayerHost(), FString());
	}
	for (const FString& Line : News)
	{
		if (Line.Contains(TEXT("host")) || Line.Contains(TEXT("ANCHORAGE")) || Line.Contains(TEXT("fallen")))
		{
			AddInfo(Line.Left(400));
		}
	}
	return true;
}

#endif
