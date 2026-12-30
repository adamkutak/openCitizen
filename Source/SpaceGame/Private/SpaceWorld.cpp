#include "SpaceWorld.h"

#include "Dom/JsonObject.h"
#include "SpaceSystem.h"

namespace
{
	constexpr int32 GoodCount = static_cast<int32>(ESpaceGood::Count);
	constexpr int32 WorksCount = static_cast<int32>(ESpaceWorks::Count);
	constexpr int32 FactionCount = static_cast<int32>(ESpaceFaction::Count);
	constexpr double Hour = FSpaceWorld::HourSeconds;
	constexpr double Day = FSpaceEconomy::DaySeconds;

	struct FWorldNewsDedup
	{
		int32 DayNumber = -1;
		TSet<uint64> Seen;
	};

	TMap<const FSpaceWorld*, FWorldNewsDedup>& NewsDedupMap()
	{
		static TMap<const FSpaceWorld*, FWorldNewsDedup> DedupByWorld;
		return DedupByWorld;
	}

	void ResetNewsDedup(const FSpaceWorld* WorldPtr)
	{
		NewsDedupMap().Remove(WorldPtr);
	}

	uint64 PackNewsKey(const int32 Tag, const int32 Polity, const int32 TargetPlace, const int32 Detail)
	{
		return (static_cast<uint64>(Tag & 0xF) << 56)
			| (static_cast<uint64>(Polity & 0xFFFF) << 40)
			| (static_cast<uint64>(TargetPlace & 0xFFFFFF) << 16)
			| static_cast<uint64>(Detail & 0xFFFF);
	}

	bool AllowDailyNews(const FSpaceWorld* WorldPtr, const int32 DayNumber, const int32 Tag, const int32 Polity, const int32 TargetPlace, const int32 Detail = 0)
	{
		FWorldNewsDedup& State = NewsDedupMap().FindOrAdd(WorldPtr);
		if (State.DayNumber != DayNumber)
		{
			State.DayNumber = DayNumber;
			State.Seen.Reset();
		}
		const uint64 Key = PackNewsKey(Tag, Polity, TargetPlace, Detail);
		if (State.Seen.Contains(Key))
		{
			return false;
		}
		State.Seen.Add(Key);
		return true;
	}

	ESpaceGood G(const ESpaceGood Which) { return Which; }
	int32 I(const ESpaceGood Which) { return static_cast<int32>(Which); }
	int32 I(const ESpaceWorks Which) { return static_cast<int32>(Which); }
	int32 I(const ESpaceFaction Which) { return static_cast<int32>(Which); }

	const ESpaceGood None_ = ESpaceGood::Count;
	const FSpaceWorksInfo Infos[WorksCount] = {
		{TEXT("Wells"), ESpaceGood::Water, {None_, None_, None_}, {0.0, 0.0, 0.0}},
		{TEXT("Farms"), ESpaceGood::Produce, {ESpaceGood::Water, None_, None_}, {0.15, 0.0, 0.0}},
		{TEXT("Ice cutters"), ESpaceGood::Water, {None_, None_, None_}, {0.0, 0.0, 0.0}},
		{TEXT("Ore pits"), ESpaceGood::Ferrite, {None_, None_, None_}, {0.0, 0.0, 0.0}},
		{TEXT("Lumenite cuts"), ESpaceGood::Lumenite, {None_, None_, None_}, {0.0, 0.0, 0.0}},
		{TEXT("Smelter"), ESpaceGood::Alloys, {ESpaceGood::Ferrite, ESpaceGood::FuelCells, None_}, {1.2, 0.15, 0.0}},
		{TEXT("Gas plant"), ESpaceGood::FuelCells, {None_, None_, None_}, {0.0, 0.0, 0.0}},
		{TEXT("Electrolysis"), ESpaceGood::FuelCells, {ESpaceGood::Water, None_, None_}, {0.8, 0.0, 0.0}},
		{TEXT("Fabs"), ESpaceGood::Electronics, {ESpaceGood::Lumenite, ESpaceGood::Alloys, None_}, {0.3, 0.3, 0.0}},
		{TEXT("Workshops"), ESpaceGood::Machinery, {ESpaceGood::Alloys, ESpaceGood::Ferrite, None_}, {0.6, 0.4, 0.0}},
		{TEXT("Clinic"), ESpaceGood::Medicine, {ESpaceGood::Produce, ESpaceGood::Electronics, None_}, {0.4, 0.05, 0.0}},
		{TEXT("Ateliers"), ESpaceGood::Luxuries, {ESpaceGood::Lumenite, ESpaceGood::Produce, None_}, {0.25, 0.3, 0.0}},
		{TEXT("Foundry"), ESpaceGood::Plating, {ESpaceGood::Alloys, ESpaceGood::FuelCells, None_}, {1.1, 0.1, 0.0}},
		{TEXT("Drive works"), ESpaceGood::Drives, {ESpaceGood::Alloys, ESpaceGood::Electronics, ESpaceGood::Lumenite}, {0.6, 0.3, 0.15}},
		{TEXT("Armoury"), ESpaceGood::Ordnance, {ESpaceGood::Alloys, ESpaceGood::Electronics, ESpaceGood::FuelCells}, {0.5, 0.3, 0.2}},
	};

	// What a thousand people use in an hour, of each good.
	const double Need[GoodCount] = {0.15, 0.06, 0.015, 0.02, 0.012, 0.05, 0.0, 0.0, 0.008, 0.01};
	// How much going without each hurts a place (food and water most).
	const double Hurts[GoodCount] = {1.6, 1.6, 0.6, 0.3, 0.2, 0.5, 0.0, 0.0, 0.1, 0.15};

	struct FTownPlan
	{
		int32 Place;
		double Population;
		double Garrison;
		TArray<TPair<ESpaceWorks, double>> Works;
	};

	const TCHAR* Given[] = {TEXT("Aurel"), TEXT("Beatrix"), TEXT("Casimir"), TEXT("Delphine"), TEXT("Evander"), TEXT("Fenna"), TEXT("Gideon"), TEXT("Honora"), TEXT("Ivo"),
		TEXT("Jessamy"), TEXT("Kasper"), TEXT("Leonie"), TEXT("Magnus"), TEXT("Nerys"), TEXT("Osric"), TEXT("Perpetua"), TEXT("Radomir"), TEXT("Sabine"), TEXT("Thaddeus"),
		TEXT("Ulla"), TEXT("Valentin"), TEXT("Wilhelmina"), TEXT("Yusuf"), TEXT("Zelda"), TEXT("Anselm"), TEXT("Brigid"), TEXT("Corvin"), TEXT("Dagny")};
	const TCHAR* Family[] = {TEXT("Achterberg"), TEXT("Blackwood"), TEXT("Castellan"), TEXT("Duvall"), TEXT("Esterhazy"), TEXT("Fairweather"), TEXT("Greaves"), TEXT("Harrowgate"),
		TEXT("Ironside"), TEXT("Kestrel"), TEXT("Lockhart"), TEXT("Montague"), TEXT("Northcote"), TEXT("Oakenshaw"), TEXT("Penhallow"), TEXT("Ravensworth"), TEXT("Stanhope"),
		TEXT("Thorne"), TEXT("Vantongeren"), TEXT("Whitlock"), TEXT("Askew"), TEXT("Brightwater"), TEXT("Coldharbour"), TEXT("Delacroix")};
	// What a lord of each realm is called, and its ruler.
	// What a lord of each of Helion's realms is called, and its ruler; the galaxy's other powers go by their kind.
	const TCHAR* LocalLord[5] = {TEXT("Commodore"), TEXT("Director"), TEXT("Elder"), TEXT("Master"), TEXT("Captain")};
	const TCHAR* LocalRuler[5] = {TEXT("First Admiral"), TEXT("Chair"), TEXT("Speaker"), TEXT("Guildmaster"), TEXT("Chief")};
	const TCHAR* KindLord[] = {TEXT("Lord"), TEXT("Admiral"), TEXT("Minister"), TEXT("Marshal"), TEXT("Director"), TEXT("Master"), TEXT("Captain"), TEXT("Commander")};
	const TCHAR* KindRuler[] = {TEXT("Lord"), TEXT("Chancellor"), TEXT("President"), TEXT("Consul"), TEXT("Chief Executive"), TEXT("Guildmaster"), TEXT("Warlord"), TEXT("Leader")};

	int32 LaneKey(const int32 A, const int32 B)
	{
		return FMath::Min(A, B) * 1024 + FMath::Max(A, B);
	}

	// A market's price of a good at a given stock, as the economy works it out.
	double PriceAtStock(const double Stock, const double Target, const ESpaceGood Which)
	{
		const double Scarce = Target / FMath::Max(Stock, Target * 0.05);
		return FSpaceEconomy::Good(Which).BasePrice * FMath::Clamp(FMath::Pow(Scarce, 0.55), 0.2, 3.0);
	}


}

const FSpaceWorksInfo& FSpaceWorld::WorksInfo(const ESpaceWorks Which)
{
	return Infos[FMath::Clamp(I(Which), 0, WorksCount - 1)];
}

uint32 FSpaceWorld::Roll()
{
	Dice ^= Dice << 13;
	Dice ^= Dice >> 17;
	Dice ^= Dice << 5;
	return Dice;
}

void FSpaceWorld::Tell(const FString& Line, const double Now, const int32 Place, FSpaceFactions& Factions)
{
	News = News.IsEmpty() ? Line : News + TEXT("  ·  ") + Line;
	Factions.Report(Line, Now, Place);
}

FString FSpaceWorld::TakeNews()
{
	FString Out = MoveTemp(News);
	News.Reset();
	return Out;
}

TArray<FSpaceClash> FSpaceWorld::TakeClashes()
{
	TArray<FSpaceClash> Out = MoveTemp(Clashes);
	Clashes.Reset();
	return Out;
}

// --- setting up ---------------------------------------------------------------------------------

void FSpaceWorld::Build(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions, const uint32 Seed)
{
	ResetNewsDedup(this);
	Dice = Seed * 2246822519u + 3266489917u;
	Towns.Reset();
	Fronts.Reset();
	Secret.Reset();
	NextMovement = 1;
	NextAgent = 1;
	RisingCount = ArrestCount = SecessionCount = OutbreakCount = 0;
	for (double& Each : Suspicion)
	{
		Each = 0.0;
	}
	WantedBits = 0;
	PlayerCorp = ESpaceFaction::None;
	CorpName.Reset();
	Owned.Reset();
	Building.Reset();
	Founded.Reset();
	NextHolding = NextProject = 1;
	CorpYesterday = 0;
	Drifts.Reset();
	Ships.Reset();
	Nobles.Reset();
	Lanes.Reset();
	Promised.Reset();
	Clashes.Reset();
	Book.Reset();
	News.Reset();
	NextFleet = NextLord = NextOrder = 1;
	NextPlace = FirstGalaxyPlace; // (built again, the same ids again)
	Feasts.Reset();
	LastFeast.Reset();
	Courted.Reset();
	PlayerSpouse = -1;
	FeastCount = MarriageCount = 0;
	Galaxy.Reset();
	Delivered = 0;
	Hauled = Dug = SiegeCount = TakenCount = 0;
	Clock = Economy.Now();
	DayDone = Economy.Day();
	PlaceNames.Reset();
	for (int32 Index = 0; Index < System.Num(); ++Index)
	{
		PlaceNames.Add(Index, System.Place(Index).Name);
	}
	for (int32 Index = 0; Index < FactionCount; ++Index)
	{
		Realms[Index] = FSpaceRealm();
		Realms[Index].Faction = static_cast<ESpaceFaction>(Index);
	}
	Nobody = FSpaceRealm();
	// The galaxy's systems and hyperlanes, Helion among them.
	MakeStars(System);

	// Helion's places: those people live in, what they number and what they work at (tonnes an hour, flourishing)., what they number and what they work at (tonnes an hour, flourishing).
	const TArray<FTownPlan> Plans = {
		{FSpaceSystem::Outpost, 12.0, 14.0, {{ESpaceWorks::Wells, 4.0}, {ESpaceWorks::Farm, 16.0}}},
		{FSpaceSystem::Station, 20.0, 25.0, {{ESpaceWorks::Clinic, 1.6}, {ESpaceWorks::Workshop, 2.2}, {ESpaceWorks::Fab, 1.8}, {ESpaceWorks::Atelier, 0.7}}},
		{FSpaceSystem::Meridian, 60.0, 35.0, {{ESpaceWorks::Farm, 8.0}, {ESpaceWorks::Fab, 2.4}, {ESpaceWorks::Workshop, 3.0}, {ESpaceWorks::Clinic, 1.8},
			{ESpaceWorks::Atelier, 1.4}}},
		{FSpaceSystem::Anchorage, 15.0, 22.0, {{ESpaceWorks::GasPlant, 7.0}, {ESpaceWorks::Smelter, 5.5}, {ESpaceWorks::IceCutter, 3.0}}},
		{FSpaceSystem::Tycho, 8.0, 12.0, {{ESpaceWorks::IceCutter, 5.0}, {ESpaceWorks::OreDig, 2.6}, {ESpaceWorks::Electrolysis, 1.4}}},
		{FSpaceSystem::Kiln, 6.0, 10.0, {{ESpaceWorks::LumeniteDig, 3.0}, {ESpaceWorks::OreDig, 2.4}}},
	};
	for (const FTownPlan& Plan : Plans)
	{
		if (!Economy.MarketAt(Plan.Place))
		{
			continue; // (the place was not built)
		}
		FSpaceSettlement Town;
		Town.Place = Plan.Place;
		Town.Star = Home;
		Town.Population = Plan.Population;
		Town.Prosperity = 55.0 + (Roll() % 20);
		Town.Garrison = Town.GarrisonMax = Plan.Garrison;
		for (const TPair<ESpaceWorks, double>& Each : Plan.Works)
		{
			Town.Works[I(Each.Key)] = Each.Value;
		}
		Towns.Add(Town);
	}
	// The rock fields.
	{
		FSpaceField Shoals;
		Shoals.Place = FSpaceSystem::Shoals;
		Shoals.Rich[I(ESpaceGood::Ferrite)] = 5000.0;
		Shoals.Rich[I(ESpaceGood::Water)] = 2200.0;
		Shoals.Rich[I(ESpaceGood::Lumenite)] = 250.0;
		FSpaceField Rings;
		Rings.Place = FSpaceSystem::Rings;
		Rings.Rich[I(ESpaceGood::Water)] = 9000.0;
		Rings.Rich[I(ESpaceGood::Ferrite)] = 3500.0;
		Rings.Rich[I(ESpaceGood::Lumenite)] = 700.0;
		for (FSpaceField* Each : {&Shoals, &Rings})
		{
			Each->Star = Home;
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				Each->Reserve[Good] = Each->Rich[Good] * (0.8 + 0.2 * Chance());
			}
			Drifts.Add(*Each);
		}
	}

	// Helion's own realms: their capitals, treasuries, lords, and the fleets each keeps up. (The Concord is a member
	// state of the Commonwealth, which it pays tribute to; the Kites are pirates.)
	const int32 Capitals[5] = {FSpaceSystem::Station, FSpaceSystem::Meridian, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, FSpaceSystem::Camp};
	const int32 Treasuries[5] = {14000, 22000, 5000, 9000, 4000};
	const int32 LordsOf[5] = {4, 3, 2, 3, 2};
	for (int32 Index = 0; Index < 5; ++Index)
	{
		FSpaceRealm& Realm = Realms[Index];
		Realm.Treasury = Treasuries[Index];
		Realm.Capital = Capitals[Index];
		AddLords(Realm.Faction, LordsOf[Index]);
	}
	Realms[I(ESpaceFaction::Concord)].Liege = ESpaceFaction::Commonwealth;
	Realms[I(ESpaceFaction::Kites)].Kind = ESpacePolity::Pirates;
	Realms[I(ESpaceFaction::Combine)].Haulers = 5;
	Realms[I(ESpaceFaction::Freeholders)].Haulers = 2;
	Realms[I(ESpaceFaction::Freeholders)].Miners = 1;
	Realms[I(ESpaceFaction::Guild)].Haulers = 3;
	Realms[I(ESpaceFaction::Guild)].Miners = 3;
	Realms[I(ESpaceFaction::Concord)].Haulers = 1;
	Realms[I(ESpaceFaction::Concord)].Patrols = 3;
	Realms[I(ESpaceFaction::Kites)].Raiders = 3;
	// Fiefs: each realm's capital is its ruler's, its other places go to its other lords in turn.
	for (FSpaceSettlement& Town : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		if (Owner >= ESpaceFaction::Count)
		{
			continue;
		}
		Town.bCapital = Realm(Owner).Capital == Town.Place;
		if (Town.bCapital)
		{
			Town.Lord = Realm(Owner).Ruler;
			continue;
		}
		for (const FSpaceLord& Lord : Nobles)
		{
			if (Lord.Faction == Owner && !Lord.bRuler && !Towns.ContainsByPredicate([&Lord](const FSpaceSettlement& Each) { return Each.Lord == Lord.Id; }))
			{
				Town.Lord = Lord.Id;
				break;
			}
		}
	}

	// The fleets that carry the system's trade, dig its rocks and keep (or break) its peace.
	const auto Fleets = [this, &System](const FSpaceFleet::EKind Kind, const ESpaceFaction Faction, const int32 Base, const int32 Count, const int32 ShipsEach)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FSpaceFleet& Made = NewFleet(Kind, Faction, Base, ShipsEach);
			// (Set off at different moments, so they do not all move together.)
			Made.Wait = (Roll() % 1000) / 1000.0 * Hour * 2.0;
		}
	};
	const auto Have = [this](const int32 Place) { return Towns.ContainsByPredicate([Place](const FSpaceSettlement& Each) { return Each.Place == Place; }); };
	if (Have(FSpaceSystem::Meridian))
	{
		Fleets(FSpaceFleet::EKind::Hauler, ESpaceFaction::Combine, FSpaceSystem::Meridian, 5, 2);
	}
	if (Have(FSpaceSystem::Outpost))
	{
		Fleets(FSpaceFleet::EKind::Hauler, ESpaceFaction::Freeholders, FSpaceSystem::Outpost, 2, 2);
	}
	if (Have(FSpaceSystem::Anchorage))
	{
		Fleets(FSpaceFleet::EKind::Hauler, ESpaceFaction::Guild, FSpaceSystem::Anchorage, 3, 2);
		Fleets(FSpaceFleet::EKind::Miner, ESpaceFaction::Guild, FSpaceSystem::Anchorage, 3, 2);
	}
	if (Have(FSpaceSystem::Station))
	{
		Fleets(FSpaceFleet::EKind::Hauler, ESpaceFaction::Concord, FSpaceSystem::Station, 1, 2);
		Fleets(FSpaceFleet::EKind::Patrol, ESpaceFaction::Concord, FSpaceSystem::Station, 2, 2);
		Fleets(FSpaceFleet::EKind::Miner, ESpaceFaction::Freeholders, FSpaceSystem::Station, 1, 2);
	}
	if (Have(FSpaceSystem::Station))
	{
		// Free traders: independents who answer to nobody and trade wherever they are let in.
		Fleets(FSpaceFleet::EKind::Hauler, ESpaceFaction::None, FSpaceSystem::Station, 6, 2);
		Fleets(FSpaceFleet::EKind::Patrol, ESpaceFaction::Concord, FSpaceSystem::Station, 1, 2);
	}
	Fleets(FSpaceFleet::EKind::Raider, ESpaceFaction::Kites, FSpaceSystem::Camp, 3, 2);
	// And the rest of the galaxy: its worlds, stations, powers, lords and fleets.
	MakeGalaxy(System, Economy, Factions);
	// Every place of the galaxy is a market the player can trade at once they get there: its warehouses are one. (The
	// books' boards send work no more than a lane away.)
	Economy.JumpsBetween = [this](const int32 A, const int32 B) { return Jumps(StarOf(A), StarOf(B)); };
	for (FSpaceSettlement& Town : Towns)
	{
		if (Town.bOwnStock)
		{
			Economy.AddMarket(Town.Place, NameOf(Town.Place), Town.Goods);
			Town.bOwnStock = false;
		}
	}
	// Who has sway where, from the start (and then each day): settled at once rather than grown into.
	for (int32 Pass = 0; Pass < 8; ++Pass)
	{
		Sway(Economy, Factions);
	}
	// Whose each place is by right (rule by anyone else is occupation), and how its people feel to begin with.
	for (FSpaceSettlement& Town : Towns)
	{
		Town.Native = Factions.Owner(Town.Place);
		Town.Unrest = UnrestTarget(Town, Factions);
	}
	News.Reset(); // (what the systems are going through at the start is not news)
	Economy.SetWorldRuns(true);
	bBuilt = true;
}

FSpaceFleet& FSpaceWorld::NewFleet(const FSpaceFleet::EKind Kind, const ESpaceFaction Faction, const int32 Home_, const int32 Count)
{
	FSpaceFleet Made;
	Made.Id = NextFleet++;
	Made.Kind = Kind;
	Made.Faction = Faction;
	Made.Home = Made.At = Home_;
	Made.Ships = Count;
	const double Each = Kind == FSpaceFleet::EKind::Hauler || Kind == FSpaceFleet::EKind::Miner ? 0.35 : Kind == FSpaceFleet::EKind::Host ? 1.2 : 1.0;
	Made.Strength = Count * Each;
	// (Helion's own haulers are small; the galaxy's bulk freighters carry the trade between systems.)
	const bool bGalaxy = StarOf(Home_) != this->Home;
	Made.Capacity = Kind == FSpaceFleet::EKind::Hauler ? (bGalaxy ? 60 : 24) * Count : Kind == FSpaceFleet::EKind::Miner ? (bGalaxy ? 30 : 18) * Count : 6 * Count;
	Made.Purse = Kind == FSpaceFleet::EKind::Hauler ? 4500 : 600;
	static const TCHAR* KindNames[] = {TEXT("haulers"), TEXT("miners"), TEXT("patrol"), TEXT("raiders"), TEXT("host")};
	Made.Name = Faction == ESpaceFaction::None ? FString(TEXT("Free traders")) : FString::Printf(TEXT("%s %s"), FSpaceFactions::Info(Faction).Short, KindNames[static_cast<int32>(Kind)]);
	Made.Captain = FString::Printf(TEXT("%s %s"), Given[Roll() % UE_ARRAY_COUNT(Given)], Family[Roll() % UE_ARRAY_COUNT(Family)]);
	Ships.Add(Made);
	return Ships.Last();
}

// --- looking things up --------------------------------------------------------------------------

FSpaceSettlement* FSpaceWorld::TownAt(const int32 Place)
{
	return Towns.FindByPredicate([Place](const FSpaceSettlement& Each) { return Each.Place == Place; });
}

const FSpaceSettlement* FSpaceWorld::Settlement(const int32 Place) const
{
	return Towns.FindByPredicate([Place](const FSpaceSettlement& Each) { return Each.Place == Place; });
}

FSpaceField* FSpaceWorld::Drift(const int32 Place)
{
	return Drifts.FindByPredicate([Place](const FSpaceField& Each) { return Each.Place == Place; });
}

const FSpaceField* FSpaceWorld::Field(const int32 Place) const
{
	return Drifts.FindByPredicate([Place](const FSpaceField& Each) { return Each.Place == Place; });
}

FSpaceFleet* FSpaceWorld::FindFleet(const int32 Id)
{
	return Ships.FindByPredicate([Id](const FSpaceFleet& Each) { return Each.Id == Id; });
}

const FSpaceFleet* FSpaceWorld::Fleet(const int32 Id) const
{
	return Ships.FindByPredicate([Id](const FSpaceFleet& Each) { return Each.Id == Id; });
}

TArray<TPair<ESpaceGood, int32>> FSpaceWorld::Plunder(const int32 FleetId, const int32 Tonnes)
{
	TArray<TPair<ESpaceGood, int32>> Taken;
	FSpaceFleet* Of = FindFleet(FleetId);
	int32 Left = Tonnes;
	while (Of && Left > 0)
	{
		int32 Most = -1;
		for (int32 Good = 0; Good < static_cast<int32>(ESpaceGood::Count); ++Good)
		{
			Most = Of->Cargo[Good] > 0 && (Most < 0 || Of->Cargo[Good] > Of->Cargo[Most]) ? Good : Most;
		}
		if (Most < 0)
		{
			break;
		}
		const int32 Take = FMath::Min(Left, Of->Cargo[Most]);
		Of->Cargo[Most] -= Take;
		Left -= Take;
		Taken.Add(TPair<ESpaceGood, int32>(static_cast<ESpaceGood>(Most), Take));
	}
	return Taken;
}

FSpaceLord* FSpaceWorld::FindLord(const int32 Id)
{
	return Nobles.FindByPredicate([Id](const FSpaceLord& Each) { return Each.Id == Id; });
}

const FSpaceLord* FSpaceWorld::Lord(const int32 Id) const
{
	return Nobles.FindByPredicate([Id](const FSpaceLord& Each) { return Each.Id == Id; });
}

const FSpaceLord* FSpaceWorld::LordOf(const int32 Place) const
{
	const FSpaceSettlement* Here = Settlement(Place);
	return Here ? Lord(Here->Lord) : nullptr;
}

TArray<const FSpaceFleet*> FSpaceWorld::Besiegers(const int32 Place) const
{
	TArray<const FSpaceFleet*> Out;
	for (const FSpaceFleet& Each : Ships)
	{
		if (Each.State == FSpaceFleet::EState::Besieging && Each.At == Place)
		{
			Out.Add(&Each);
		}
	}
	return Out;
}

TArray<const FSpaceFleet*> FSpaceWorld::Inbound(const int32 Place) const
{
	TArray<const FSpaceFleet*> Out;
	for (const FSpaceFleet& Each : Ships)
	{
		if (Each.State == FSpaceFleet::EState::Travelling && Each.To == Place)
		{
			Out.Add(&Each);
		}
	}
	return Out;
}

TArray<int32> FSpaceWorld::Ports() const
{
	TArray<int32> Out;
	for (const FSpaceSettlement& Each : Towns)
	{
		Out.Add(Each.Place);
	}
	return Out;
}

int32 FSpaceWorld::Capital(const ESpaceFaction Which, const FSpaceFactions& Factions) const
{
	const int32 Seat = Realm(Which).Capital;
	return Seat >= 0 && (Factions.Owner(Seat) == Which || IsPirate(Which)) ? Seat : -1;
}

double FSpaceWorld::LaneSeconds(const FSpaceSystem& System, const int32 From, const int32 To) const
{
	if (From < 0 || To < 0 || From == To)
	{
		return 30.0;
	}
	const int32 A = StarOf(From);
	const int32 B = StarOf(To);
	if (A == B && A == Home && From < FirstGalaxyPlace && To < FirstGalaxyPlace)
	{
		const double Km = planet::length(System.Place(From).CentreM - System.Place(To).CentreM) / 1000.0;
		return 70.0 * (1.0 + FMath::LogX(10.0, 1.0 + Km / 300.0));
	}
	// Out to the system's jump point, a jump (about six hours) for each hyperlane, and in from the jump point at the far end.
	return (A == B ? 150.0 : 120.0 + Jumps(A, B) * 300.0);
}

double FSpaceWorld::Danger(const int32 From, const int32 To) const
{
	const double* Blood = Lanes.Find(LaneKey(From, To));
	const double* Here = Lanes.Find(LaneKey(To, To));
	return FMath::Clamp(((Blood ? *Blood : 0.0) + (Here ? *Here : 0.0) * 0.5) / 3.0, 0.0, 1.0);
}

int32 FSpaceWorld::StarOf(const int32 Place) const
{
	if (const FSpaceSettlement* Town = Settlement(Place))
	{
		return Town->Star;
	}
	if (const FSpaceField* Rocks = Field(Place))
	{
		return Rocks->Star;
	}
	return Place >= 0 && Place < FirstGalaxyPlace ? Home : -1;
}

int32 FSpaceWorld::Jumps(const int32 StarA, const int32 StarB) const
{
	const int32 Count = Galaxy.Num();
	if (StarA < 0 || StarB < 0 || StarA >= Count || StarB >= Count)
	{
		return StarA == StarB ? 0 : 99;
	}
	return JumpTable.IsValidIndex(StarA * Count + StarB) ? JumpTable[StarA * Count + StarB] : 99;
}

TArray<int32> FSpaceWorld::Nearby(const int32 Place, const int32 MaxJumps) const
{
	TArray<int32> Out;
	const int32 Star = StarOf(Place);
	for (const FSpaceSettlement& Town : Towns)
	{
		if (Jumps(Star, Town.Star) <= MaxJumps)
		{
			Out.Add(Town.Place);
		}
	}
	return Out;
}

FSpaceStock* FSpaceWorld::StockOf(FSpaceEconomy& Economy, const int32 Place, const ESpaceGood Which)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (Town && Town->bOwnStock)
	{
		FSpaceStock& Stock = Town->Goods[I(Which)];
		return Stock.Target > 0.0 ? &Stock : nullptr;
	}
	return Economy.StockAt(Place, Which);
}

double FSpaceWorld::PriceOf(FSpaceEconomy& Economy, const int32 Place, const ESpaceGood Which)
{
	const FSpaceStock* Stock = StockOf(Economy, Place, Which);
	return Stock ? PriceAtStock(Stock->Stock, Stock->Target, Which) : 0.0;
}

bool FSpaceWorld::Foes(const FSpaceFactions& Factions, const ESpaceFaction A, const ESpaceFaction B) const
{
	// At war, or pirates and the independents they prey on.
	const bool bPrey = (IsPirate(A) && B == ESpaceFaction::None) || (IsPirate(B) && A == ESpaceFaction::None);
	return bPrey || Factions.AtWar(A, B);
}

bool FSpaceWorld::MakesWar(const ESpaceFaction Which) const
{
	const ESpacePolity Kind = Realm(Which).Kind;
	return Which < ESpaceFaction::Count && (Kind == ESpacePolity::Local || Kind == ESpacePolity::Government || Kind == ESpacePolity::Member || Kind == ESpacePolity::State
		|| Kind == ESpacePolity::Rebels)
		&& !IsPirate(Which);
}

planet::Vec3d FSpaceWorld::FleetAt(const FSpaceFleet& Each, const FSpaceSystem& System) const
{
	// Only the system the player is in has places with positions (Helion's own, or the stand-ins the game has put up for
	// another's): elsewhere a fleet is "in such a system", far beyond sight.
	const planet::Vec3d Away(1.0e15, 0.0, 0.0);
	const int32 Local = LocalStar >= 0 ? LocalStar : Home;
	const auto Where = [&](const int32 Place)
	{
		if (Place < 0 || StarOf(Place) != Local)
		{
			return Away;
		}
		if (const planet::Vec3d* At = LocalAt.Find(Place))
		{
			return *At;
		}
		return Place < FirstGalaxyPlace && Local == Home ? System.Place(Place).CentreM : Away;
	};
	// (A lane in or out of the system runs through its gate to the next star along it.)
	const auto GateOf = [&](const int32 OtherPlace)
	{
		const planet::Vec3d* Gate = LaneGates.Find(StarOf(OtherPlace));
		return Gate ? *Gate : JumpPointM;
	};
	if (Each.State == FSpaceFleet::EState::Travelling && Each.From >= 0 && Each.To >= 0)
	{
		const bool bFromHere = StarOf(Each.From) == Local;
		const bool bToHere = StarOf(Each.To) == Local;
		if (bFromHere && bToHere)
		{
			const planet::Vec3d A = Where(Each.From);
			const planet::Vec3d B = Where(Each.To);
			return A + (B - A) * FMath::Clamp(Each.Leg, 0.0, 1.0);
		}
		// Leaving Helion by its jump point, or coming in by it: seen on the way out or in, and then gone.
		const double Share = 0.15;
		if (bFromHere && Each.Leg < Share)
		{
			const planet::Vec3d A = Where(Each.From);
			return A + (GateOf(Each.To) - A) * (Each.Leg / Share);
		}
		if (bToHere && Each.Leg > 1.0 - Share)
		{
			const planet::Vec3d B = Where(Each.To);
			const planet::Vec3d Gate = GateOf(Each.From);
			return Gate + (B - Gate) * ((Each.Leg - (1.0 - Share)) / Share);
		}
		return Away;
	}
	if (Each.At >= 0 && StarOf(Each.At) == Local && Each.State != FSpaceFleet::EState::Docked && Local != Home)
	{
		// (Out at a place of the system the player is in: holding station a little off it.)
		return Where(Each.At) + planet::Vec3d(1.0, 0.0, 0.0) * 60000.0;
	}
	if (Each.At >= 0 && Each.At < FirstGalaxyPlace && Each.State != FSpaceFleet::EState::Docked)
	{
		// (Out at a place on the ground, they hold station in orbit over it, where they can be found.)
		const planet::Vec3d At = Where(Each.At);
		return planet::length(At) < System.HomeRadiusM() + 50000.0 ? planet::normalized(At) * (System.HomeRadiusM() + 80000.0) : At;
	}
	return Each.At >= 0 ? Where(Each.At) : Away;
}

int32 FSpaceWorld::NearestFriendly(const ESpaceFaction Which, const int32 From, const FSpaceSystem& System, const FSpaceFactions& Factions) const
{
	if (IsPirate(Which))
	{
		return Realm(Which).Capital;
	}
	int32 Best = -1;
	double BestS = 1.0e18;
	for (const FSpaceSettlement& Each : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Each.Place);
		if ((Owner == Which || (!Factions.AtWar(Owner, Which) && Factions.Between(Owner, Which) > 0)) && !UnderSiege(Each.Place))
		{
			const double S = LaneSeconds(System, From, Each.Place) * (Owner == Which ? 0.7 : 1.0);
			if (S < BestS)
			{
				BestS = S;
				Best = Each.Place;
			}
		}
	}
	return Best;
}

bool FSpaceWorld::Welcome(const FSpaceFleet& Each, const int32 Place, const FSpaceFactions& Factions) const
{
	if (IsPirate(Each.Faction))
	{
		return Place == Realm(Each.Faction).Capital || Factions.Owner(Place) == Each.Faction;
	}
	const FSpaceSettlement* Port = Settlement(Place);
	if (!Port || Port->Kind == ESpaceTownKind::Haven)
	{
		return false;
	}
	// The player's own captains keep to what they have been told (their home port is always open to them).
	if (Each.bPlayers && Place != Each.Home && (Each.Avoid.Contains(Place) || (Each.Only.Num() > 0 && !Each.Only.Contains(Place))))
	{
		return false;
	}
	return !Factions.AtWar(Factions.Owner(Place), Each.Faction) && !UnderSiege(Place);
}

int32 FSpaceWorld::FreighterOrder(const int32 FleetId, const int32 Place) const
{
	const FSpaceFleet* Each = Fleet(FleetId);
	return !Each ? 0 : Each->Only.Contains(Place) ? 1 : Each->Avoid.Contains(Place) ? 2 : 0;
}

void FSpaceWorld::SetFreighterOrder(const int32 FleetId, const int32 Place, const int32 Order)
{
	FSpaceFleet* Each = FindFleet(FleetId);
	if (!Each || !Each->bPlayers)
	{
		return;
	}
	Each->Only.Remove(Place);
	Each->Avoid.Remove(Place);
	if (Order == 1)
	{
		Each->Only.Add(Place);
	}
	else if (Order == 2)
	{
		Each->Avoid.Add(Place);
	}
}

TArray<int32> FSpaceWorld::FreighterReach(const int32 FleetId) const
{
	const FSpaceFleet* Each = Fleet(FleetId);
	TArray<int32> Out;
	if (Each)
	{
		for (const int32 Place : Nearby(Each->Home, Reach(*Each)))
		{
			const FSpaceSettlement* Port = Settlement(Place);
			if (Port && Port->Kind != ESpaceTownKind::Haven && Place != Each->Home)
			{
				Out.Add(Place);
			}
		}
	}
	return Out;
}

// --- time going on --------------------------------------------------------------------------

void FSpaceWorld::Tick(const double DeltaSeconds, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	if (!bBuilt || DeltaSeconds <= 0.0)
	{
		return;
	}
	// (Long steps, as a check runs days through, are taken a few seconds at a time.)
	double Left = DeltaSeconds;
	while (Left > 0.0)
	{
		const double Step = FMath::Min(Left, 5.0);
		Left -= Step;
		Clock += Step;
		WorkClock += Step;
		if (WorkClock >= Hour * 0.25)
		{
			const double Hours = WorkClock / Hour;
			WorkClock = 0.0;
			Work(Hours, Economy, Factions);
			BuildShips(Hours, Economy, Factions);
			TickProjects(Hours, Economy, Factions);
			Regrow(Hours);
			// What is on its way where, from what the haulers really carry (one lost on the way delivers nothing).
			Promised.Reset();
			for (const FSpaceFleet& Each : Ships)
			{
				if (Each.Kind == FSpaceFleet::EKind::Hauler && Each.Moving() && Each.Plan < ESpaceGood::Count)
				{
					Promised.FindOrAdd(Each.To * 32 + I(Each.Plan)) += Each.Cargo[I(Each.Plan)];
				}
			}
			Sieges(Hours, Factions, Economy);
			for (TPair<int32, double>& Lane : Lanes)
			{
				Lane.Value *= FMath::Pow(0.93, Hours);
			}
		}
		for (int32 Index = 0; Index < Ships.Num(); ++Index)
		{
			TickFleet(Ships[Index], Step, System, Economy, Factions);
		}
		Ships.RemoveAll([](const FSpaceFleet& Each) { return Each.State == FSpaceFleet::EState::Gone && Each.Shown == 0; });
		MeetClock += Step;
		if (MeetClock >= 10.0)
		{
			MeetClock = 0.0;
			Meetings(System, Factions);
		}
		ThinkClock += Step;
		if (ThinkClock >= Hour)
		{
			ThinkClock = 0.0;
			Politics(System, Economy, Factions);
			PostWork(Economy, Factions);
		}
		if (Economy.Day() > DayDone)
		{
			DayDone = Economy.Day();
			Daily(Economy, Factions);
		}
	}
}

void FSpaceWorld::Work(const double Hours, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	for (FSpaceSettlement& Town : Towns)
	{
		const bool bBesieged = UnderSiege(Town.Place);
		// (A poor place works slower, but not so much slower that going short once sends it to ruin.)
		const double Pace = (0.78 + 0.22 * Town.Prosperity / 100.0) * (bBesieged ? 0.7 : 1.0) * StatePace(Town.Star) * UndergroundPace(Town);
		double Made[GoodCount] = {};
		double Used[GoodCount] = {};
		// The works: each makes what it can from what is in the warehouses, and stops when its own goods have nowhere to go.
		for (int32 Kind = 0; Kind < WorksCount; ++Kind)
		{
			const double Level = Town.Works[Kind];
			if (Level <= 0.0)
			{
				continue;
			}
			const FSpaceWorksInfo& Info = Infos[Kind];
			FSpaceStock* Out = StockOf(Economy, Town.Place, Info.Out);
			if (!Out)
			{
				continue;
			}
			double Want = Level * Pace * Hours * (Kind == I(ESpaceWorks::Farm) && Clock < Town.PlentyUntil ? 1.5 : 1.0);
			Want = FMath::Min(Want, FMath::Max(Out->Target * 3.0 - Out->Stock, 0.0));
			for (int32 Input = 0; Input < 3; ++Input)
			{
				if (Info.In[Input] < ESpaceGood::Count && Info.PerTonne[Input] > 0.0)
				{
					const FSpaceStock* In = StockOf(Economy, Town.Place, Info.In[Input]);
					Want = FMath::Min(Want, In ? In->Stock / Info.PerTonne[Input] : 0.0);
				}
			}
			if (Want <= 0.0)
			{
				continue;
			}
			for (int32 Input = 0; Input < 3; ++Input)
			{
				if (Info.In[Input] < ESpaceGood::Count && Info.PerTonne[Input] > 0.0)
				{
					if (FSpaceStock* In = StockOf(Economy, Town.Place, Info.In[Input]))
					{
						In->Stock = FMath::Max(In->Stock - Want * Info.PerTonne[Input], 0.0);
						Used[I(Info.In[Input])] += Want * Info.PerTonne[Input];
					}
				}
			}
			Out->Stock += Want;
			Made[I(Info.Out)] += Want;
		}
		// The people: what they eat, drink and wear out, and how they fare for it.
		double Hurt = 0.0;
		double Wanting = 0.0;
		const bool bSick = Clock < Town.SickUntil;
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			const double Wants = Town.Population * Need[Good] * Hours * (bSick && Good == I(ESpaceGood::Medicine) ? 4.0 : 1.0);
			if (Wants <= 0.0)
			{
				continue;
			}
			FSpaceStock* Here = StockOf(Economy, Town.Place, static_cast<ESpaceGood>(Good));
			const double Got = Here ? FMath::Min(Here->Stock, Wants) : 0.0;
			if (Here)
			{
				Here->Stock -= Got;
			}
			Used[Good] += Got;
			const double Short = 1.0 - Got / Wants;
			Town.Short[Good] = FMath::Lerp(Town.Short[Good], Short, FMath::Min(Hours / 24.0, 1.0));
			Hurt += Short * Hurts[Good];
			Wanting += Hurts[Good];
		}
		const double Plenty = 1.0 - Hurt / FMath::Max(Wanting, 0.001);
		// Well supplied, a place slowly prospers; short of food and water it falls back fast.
		// (A light tax lets a place grow a little faster; a heavy one wears it down.)
		const double Taxed = Town.Tax == 0 ? 0.08 : Town.Tax == 2 ? -0.1 : 0.0;
		Town.Prosperity = FMath::Clamp(Town.Prosperity + ((Plenty > 0.9 ? 0.25 : (Plenty - 0.9) * 2.0) + Taxed) * Hours - (bBesieged ? 0.4 * Hours : 0.0), 5.0, 100.0);
		const double Hunger = FMath::Max(Town.Short[I(ESpaceGood::Produce)], Town.Short[I(ESpaceGood::Water)]);
		Town.Population = FMath::Max(Town.Population * (1.0 + (Town.Prosperity > 65.0 && Hunger < 0.1 ? 0.0003 : Hunger > 0.5 ? -0.0015 : 0.0) * Hours), 1.0);
		// (Sick and without medicine, people die.)
		if (bSick && Town.Short[I(ESpaceGood::Medicine)] > 0.3)
		{
			Town.Population = FMath::Max(Town.Population * (1.0 - 0.0008 * Town.Short[I(ESpaceGood::Medicine)] * Hours), 1.0);
		}
		// The garrison is made good, slowly, while the place is not shut in.
		if (!bBesieged)
		{
			Town.Garrison = FMath::Min(Town.Garrison + 0.25 * Hours * (0.5 + Town.Prosperity / 100.0), Town.GarrisonMax);
			Town.SiegeSince = 0.0;
		}
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			Town.LastMade[Good] = Made[Good] / Hours;
			Town.LastUsed[Good] = Used[Good] / Hours;
		}
	}
}

void FSpaceWorld::Regrow(const double Hours)
{
	// Rock fields are big: what is mined out of the near parts is found again further in, slowly.
	for (FSpaceField& Each : Drifts)
	{
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			Each.Reserve[Good] += (Each.Rich[Good] - Each.Reserve[Good]) * (1.0 - FMath::Pow(0.997, Hours));
		}
	}
}

// --- fleets ---------------------------------------------------------------------------------------

void FSpaceWorld::Send(FSpaceFleet& Each, const int32 To, const FSpaceSystem& System)
{
	if (To < 0)
	{
		Each.Wait = Hour;
		return;
	}
	const int32 From = Each.At >= 0 ? Each.At : Each.To;
	Each.From = From;
	Each.To = To;
	Each.Leg = 0.0;
	Each.LegSeconds = LaneSeconds(System, From, To) * (0.9 + 0.2 * Chance()) * (1.0 + Each.Hurt * 0.3);
	Each.At = -1;
	Each.State = FSpaceFleet::EState::Travelling;
}

void FSpaceWorld::TickFleet(FSpaceFleet& Each, const double DeltaSeconds, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	if (Each.State == FSpaceFleet::EState::Gone || Each.Shown > 0)
	{
		return; // (while the player can see it, the game moves it)
	}
	if (Each.State == FSpaceFleet::EState::Travelling)
	{
		Each.Leg += DeltaSeconds / FMath::Max(Each.LegSeconds, 1.0);
		if (Each.Leg >= 1.0)
		{
			Each.At = Each.To;
			Each.Leg = 1.0;
			Each.State = FSpaceFleet::EState::Docked;
			Each.Wait = 0.0;
			Arrive(Each, Economy, Factions);
		}
		return;
	}
	// In a friendly port, ships are mended.
	if (Each.State == FSpaceFleet::EState::Docked && Welcome(Each, Each.At, Factions))
	{
		Each.Hurt = FMath::Max(Each.Hurt - 0.05 * DeltaSeconds / Hour, 0.0);
	}
	// Miners dig while they are at a field.
	if (Each.Kind == FSpaceFleet::EKind::Miner && Each.State == FSpaceFleet::EState::Working && Each.Plan < ESpaceGood::Count)
	{
		if (FSpaceField* Rocks = Drift(Each.At))
		{
			double& Left = Rocks->Reserve[I(Each.Plan)];
			const double Rate = Each.Ships * 3.0 * FMath::Pow(FMath::Clamp(Left / FMath::Max(Rocks->Rich[I(Each.Plan)], 1.0), 0.05, 1.0), 0.35);
			const double Cut = FMath::Min3(Rate * DeltaSeconds / Hour, Left, static_cast<double>(Each.Capacity - Each.Held()));
			Left -= Cut;
			// (Whole tonnes in the hold; what is cut toward the next waits loose.)
			Each.Loose += Cut;
			const int32 Whole = FMath::FloorToInt32(Each.Loose);
			Each.Loose -= Whole;
			Each.Cargo[I(Each.Plan)] += Whole;
			Dug += Whole;
			if (Each.Held() >= Each.Capacity || Left < 1.0)
			{
				Each.Wait = 0.0;
				Each.State = FSpaceFleet::EState::Docked;
			}
			else
			{
				return;
			}
		}
	}
	if (Each.State == FSpaceFleet::EState::Besieging)
	{
		return; // (the siege goes on until it is won, broken or given up: see Sieges and Politics)
	}
	Each.Wait -= DeltaSeconds;
	if (Each.Wait <= 0.0)
	{
		Decide(Each, System, Economy, Factions);
	}
}

void FSpaceWorld::Arrive(FSpaceFleet& Each, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	const int32 Here = Each.At;
	switch (Each.Kind)
	{
	case FSpaceFleet::EKind::Hauler:
	case FSpaceFleet::EKind::Miner:
		if (Drift(Here) && Each.Kind == FSpaceFleet::EKind::Miner)
		{
			Each.State = FSpaceFleet::EState::Working;
			return;
		}
		if (Welcome(Each, Here, Factions))
		{
			SellAll(Each, Here, Economy, Factions);
			Each.Wait = Hour * (0.4 + 0.5 * Chance()); // unloading and loading
		}
		else
		{
			Each.Wait = 0.0; // (turned away: think again at once)
		}
		break;
	case FSpaceFleet::EKind::Raider:
		if (Here == Realm(Each.Faction).Capital)
		{
			// What was taken is sold off to the system's back doors: half its worth.
			int32 Value = 0;
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				Value += FMath::RoundToInt32(Each.Cargo[Good] * FSpaceEconomy::Good(static_cast<ESpaceGood>(Good)).BasePrice * 0.5);
				Each.Cargo[Good] = 0;
			}
			Each.Purse += Value / 2;
			RealmOf(Each.Faction).Treasury += Value - Value / 2;
			Each.Wait = Hour * (1.0 + Chance());
		}
		else
		{
			Each.State = FSpaceFleet::EState::Working;
			Each.Wait = Hour * (3.0 + 3.0 * Chance()); // lying in wait
		}
		break;
	case FSpaceFleet::EKind::Patrol:
		Each.State = Welcome(Each, Here, Factions) ? FSpaceFleet::EState::Docked : FSpaceFleet::EState::Working;
		Each.Wait = Hour * (2.5 + 2.0 * Chance());
		break;
	case FSpaceFleet::EKind::Host:
	{
		const ESpaceFaction Owner = Factions.Owner(Here);
		if (Settlement(Here) && Owner < ESpaceFaction::Count && Factions.AtWar(Owner, Each.Faction) && !IsPirate(Each.Faction))
		{
			if (!UnderSiege(Here))
			{
				++SiegeCount;
				Tell(FString::Printf(TEXT("%s has laid siege to %s."), *Each.Captain, *NameOf(Here)), Clock, Here, Factions);
			}
			Each.State = FSpaceFleet::EState::Besieging;
			Each.Wait = Hour;
		}
		else
		{
			Each.State = Welcome(Each, Here, Factions) ? FSpaceFleet::EState::Docked : FSpaceFleet::EState::Working;
			Each.Wait = Hour * (1.0 + Chance());
		}
		break;
	}
	}
}

void FSpaceWorld::SellAll(FSpaceFleet& Each, const int32 Place, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	int32 Takings = 0;
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		const int32 Aboard = Each.Cargo[Good];
		if (Aboard <= 0)
		{
			continue;
		}
		FSpaceStock* Stock = StockOf(Economy, Place, static_cast<ESpaceGood>(Good));
		const int32 Room = Stock ? FMath::FloorToInt32(FMath::Max(Stock->Target * 4.0 - Stock->Stock, 0.0)) : 0;
		const int32 Tonnes = FMath::Min(Aboard, Room);
		if (Tonnes <= 0)
		{
			continue; // (carried on, to sell somewhere that wants it)
		}
		const double Price = PriceAtStock(Stock->Stock + Tonnes * 0.5, Stock->Target, static_cast<ESpaceGood>(Good));
		Stock->Stock += Tonnes;
		Takings += FMath::RoundToInt32(Price * Tonnes * 0.97);
		// Relief for a place going short of it, paid by its owners while they can.
		if (const FSpaceSettlement* Wanting = Settlement(Place); Wanting && Wanting->Short[Good] > 0.05)
		{
			FSpaceRealm& Payer = RealmOf(Factions.Owner(Place));
			const int32 Bonus = FMath::Min(FMath::RoundToInt32(Price * Tonnes * 4.0 * FMath::Pow(Wanting->Short[Good], 1.2)), FMath::Max(Payer.Treasury, 0));
			Payer.Treasury -= Bonus;
			Takings += Bonus;
		}
		Each.Cargo[Good] -= Tonnes;
		Each.Sold += Tonnes;
		Hauled += Tonnes;
		if (int32* Owed = Promised.Find(Place * 32 + Good))
		{
			*Owed = FMath::Max(*Owed - Tonnes, 0);
		}
	}
	Each.Purse += Takings;
	// The place's owners take their dues on what changes hands.
	const ESpaceFaction Owner = Factions.Owner(Place);
	if (Owner < ESpaceFaction::Count)
	{
		RealmOf(Owner).Treasury += Takings / 33;
	}
}

void FSpaceWorld::Decide(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	switch (Each.Kind)
	{
	case FSpaceFleet::EKind::Hauler: DecideTrade(Each, System, Economy, Factions); break;
	case FSpaceFleet::EKind::Miner: DecideMine(Each, System, Economy, Factions); break;
	case FSpaceFleet::EKind::Patrol: DecidePatrol(Each, System, Factions); break;
	case FSpaceFleet::EKind::Raider: DecideRaid(Each, System, Factions); break;
	case FSpaceFleet::EKind::Host: DecideHost(Each, System, Economy, Factions); break;
	}
}

void FSpaceWorld::DecideTrade(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	const int32 Here = Each.At;
	// Anything still aboard is taken where it fetches most.
	if (Each.Held() > 0)
	{
		int32 Best = -1;
		double BestValue = 0.0;
		for (const int32 Port : Nearby(Here, Reach(Each)))
		{
			if (Port == Here || !Welcome(Each, Port, Factions))
			{
				continue;
			}
			double Value = 0.0;
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				Value += Each.Cargo[Good] * PriceOf(Economy, Port, static_cast<ESpaceGood>(Good));
			}
			Value /= (LaneSeconds(System, Here, Port) / Hour + 1.0) * (1.0 + Danger(Here, Port));
			if (Value > BestValue)
			{
				BestValue = Value;
				Best = Port;
			}
		}
		Send(Each, Best >= 0 ? Best : NearestFriendly(Each.Faction, Here, System, Factions), System);
		return;
	}
	if (!Welcome(Each, Here, Factions))
	{
		Send(Each, NearestFriendly(Each.Faction, Here, System, Factions), System);
		return;
	}
	// The best thing to buy here and where to take it: what it will fetch there over what it costs here, less the
	// time on the lane and the chance of losing it on the way, by the hour.
	double BestScore = 0.0;
	int32 BestTo = -1;
	ESpaceGood BestGood = ESpaceGood::Count;
	int32 BestTonnes = 0;
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		const ESpaceGood Which = static_cast<ESpaceGood>(Good);
		const FSpaceStock* Source = StockOf(Economy, Here, Which);
		if (!Source)
		{
			continue;
		}
		const double Spare = Source->Stock - Source->Target * 0.6;
		if (Spare < 4.0)
		{
			continue;
		}
		for (const int32 Port : Nearby(Here, Reach(Each)))
		{
			const FSpaceStock* Sink = StockOf(Economy, Port, Which);
			if (Port == Here || !Sink || !Welcome(Each, Port, Factions))
			{
				continue;
			}
			const int32* Owed = Promised.Find(Port * 32 + Good);
			const double Wanted = Sink->Target * 1.3 - Sink->Stock - (Owed ? *Owed : 0);
			const double BuyAt = PriceAtStock(Source->Stock, Source->Target, Which);
			int32 Tonnes = FMath::FloorToInt32(FMath::Min3(Spare, Wanted, static_cast<double>(Each.Capacity)));
			Tonnes = FMath::Min(Tonnes, FMath::FloorToInt32(Each.Purse / FMath::Max(BuyAt * 1.1, 1.0)));
			if (Tonnes < 4)
			{
				continue;
			}
			const double Paid = PriceAtStock(Source->Stock - Tonnes * 0.5, Source->Target, Which) * 1.03;
			// (A place whose people are going short pays over the odds for it: its owners see to that.)
			const FSpaceSettlement* Wanting = Settlement(Port);
			// (And a realm's own haulers see first to its own places that are going without: that is what they are for.)
			const double Going = Wanting ? Wanting->Short[Good] : 0.0;
			const double Relief = (1.0 + 4.0 * FMath::Pow(Going, 1.2)) * (Factions.Owner(Port) == Each.Faction ? 1.0 + 2.5 * Going : 1.0);
			const double Fetch = PriceAtStock(Sink->Stock + (Owed ? *Owed : 0) + Tonnes * 0.5, Sink->Target, Which) * 0.97 * Relief;
			const double Hours = LaneSeconds(System, Here, Port) / Hour;
			// (The player's own captains are careful with the player's ships: danger counts twice with them.)
			const double Profit = (Fetch - Paid) * Tonnes - Each.Ships * 25.0 * Hours - Danger(Here, Port) * Fetch * Tonnes * (Each.bPlayers ? 1.2 : 0.6);
			const double Score = Profit / (Hours + 1.0);
			if (Score > BestScore)
			{
				BestScore = Score;
				BestTo = Port;
				BestGood = Which;
				BestTonnes = Tonnes;
			}
		}
	}
	if (BestTo < 0)
	{
		// Nothing worth carrying from here: the best trip that starts somewhere near, gone to empty. (As a caravan master
		// does: where is it cheap, where is it dear, and is the run there and on worth the days?)
		double BestTrip = 0.0;
		int32 TripFrom = -1;
		for (const int32 Source : Nearby(Here, FMath::Min(Reach(Each), 1)))
		{
			if (Source == Here || !Welcome(Each, Source, Factions))
			{
				continue;
			}
			const double Out = LaneSeconds(System, Here, Source) / Hour;
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				const ESpaceGood Which = static_cast<ESpaceGood>(Good);
				const FSpaceStock* From = StockOf(Economy, Source, Which);
				if (!From || From->Stock - From->Target * 0.6 < Each.Capacity * 0.3)
				{
					continue;
				}
				for (const int32 Port : Nearby(Source, Reach(Each)))
				{
					const FSpaceStock* Sink = StockOf(Economy, Port, Which);
					if (Port == Source || !Sink || !Welcome(Each, Port, Factions))
					{
						continue;
					}
					const int32* Owed = Promised.Find(Port * 32 + Good);
					const double Room = FMath::Min3(From->Stock - From->Target * 0.6, Sink->Target * 1.3 - Sink->Stock - (Owed ? *Owed : 0), static_cast<double>(Each.Capacity));
					if (Room < Each.Capacity * 0.3)
					{
						continue;
					}
					const FSpaceSettlement* Wanting = Settlement(Port);
					const double Going = Wanting ? Wanting->Short[Good] : 0.0;
					const double Gain = (PriceAtStock(Sink->Stock + Room * 0.5, Sink->Target, Which) * (1.0 + 4.0 * FMath::Pow(Going, 1.2)) * 0.97
						- PriceAtStock(From->Stock - Room * 0.5, From->Target, Which) * 1.03) * Room;
					const double Hours = Out + LaneSeconds(System, Source, Port) / Hour;
					const double Score = (Gain - Each.Ships * 25.0 * Hours) / (Hours + 1.0);
					if (Score > BestTrip)
					{
						BestTrip = Score;
						TripFrom = Source;
					}
				}
			}
		}
		if (TripFrom >= 0)
		{
			Send(Each, TripFrom, System);
			return;
		}
		// Nothing anywhere near: try home, or wait for the market to turn.
		if (Here != Each.Home && Welcome(Each, Each.Home, Factions) && Chance() < 0.5)
		{
			Send(Each, Each.Home, System);
		}
		else
		{
			const TArray<int32> All = Nearby(Here, FMath::Min(Reach(Each), 1));
			const int32 Elsewhere = All.Num() > 0 ? All[Roll() % All.Num()] : -1;
			if (Elsewhere >= 0 && Elsewhere != Here && Welcome(Each, Elsewhere, Factions) && Chance() < 0.35)
			{
				Send(Each, Elsewhere, System);
			}
			else
			{
				Each.Wait = Hour * (0.7 + 0.6 * Chance());
			}
		}
		return;
	}
	FSpaceStock* Source = StockOf(Economy, Here, BestGood);
	const double Cost = PriceAtStock(Source->Stock - BestTonnes * 0.5, Source->Target, BestGood) * 1.03 * BestTonnes;
	Source->Stock -= BestTonnes;
	Each.Purse -= FMath::RoundToInt32(Cost);
	Each.Cargo[I(BestGood)] += BestTonnes;
	Each.Plan = BestGood;
	Promised.FindOrAdd(BestTo * 32 + I(BestGood)) += BestTonnes;
	const ESpaceFaction Owner = Factions.Owner(Here);
	if (Owner < ESpaceFaction::Count)
	{
		RealmOf(Owner).Treasury += FMath::RoundToInt32(Cost / 33.0);
	}
	Send(Each, BestTo, System);
}

void FSpaceWorld::DecideMine(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	const int32 Here = Each.At >= 0 ? Each.At : Each.To;
	if (Each.Held() >= Each.Capacity * 0.7 || (Each.Held() > 0 && Drift(Here)))
	{
		// Full: to whichever port pays best for it.
		int32 Best = -1;
		double BestValue = 0.0;
		for (const int32 Port : Nearby(Here, Reach(Each)))
		{
			if (!Welcome(Each, Port, Factions))
			{
				continue;
			}
			double Value = 0.0;
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				if (const FSpaceStock* Sink = StockOf(Economy, Port, static_cast<ESpaceGood>(Good)); Sink && Each.Cargo[Good] > 0)
				{
					Value += Each.Cargo[Good] * PriceAtStock(Sink->Stock + Each.Cargo[Good] * 0.5, Sink->Target, static_cast<ESpaceGood>(Good));
				}
			}
			Value /= (LaneSeconds(System, Here, Port) / Hour + 1.0) * (1.0 + Danger(Here, Port));
			if (Value > BestValue)
			{
				BestValue = Value;
				Best = Port;
			}
		}
		Send(Each, Best >= 0 ? Best : NearestFriendly(Each.Faction, Here, System, Factions), System);
		return;
	}
	if (Each.Held() > 0 && Welcome(Each, Here, Factions))
	{
		SellAll(Each, Here, Economy, Factions);
	}
	// Out to dig whatever is most wanted, where there is most of it to be had, nearest first.
	double BestScore = 0.0;
	int32 BestField = -1;
	ESpaceGood BestGood = ESpaceGood::Count;
	for (const FSpaceField& Rocks : Drifts)
	{
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			if (Rocks.Reserve[Good] < Each.Capacity)
			{
				continue;
			}
			double Price = 0.0;
			for (const int32 Port : Nearby(Rocks.Place, Reach(Each)))
			{
				const FSpaceStock* Sink = StockOf(Economy, Port, static_cast<ESpaceGood>(Good));
				if (Sink && Welcome(Each, Port, Factions) && Sink->Stock + Each.Capacity < Sink->Target * 4.0)
				{
					Price = FMath::Max(Price, PriceAtStock(Sink->Stock + Each.Capacity * 0.5, Sink->Target, static_cast<ESpaceGood>(Good)));
				}
			}
			const double Plenty = FMath::Pow(FMath::Clamp(Rocks.Reserve[Good] / FMath::Max(Rocks.Rich[Good], 1.0), 0.05, 1.0), 0.35);
			const double Hours = LaneSeconds(System, Here, Rocks.Place) / Hour * 2.0 + Each.Capacity / (Each.Ships * 3.0 * Plenty);
			const double Score = Price * Each.Capacity / Hours / (1.0 + Danger(Here, Rocks.Place) * 1.5);
			if (Score > BestScore)
			{
				BestScore = Score;
				BestField = Rocks.Place;
				BestGood = static_cast<ESpaceGood>(Good);
			}
		}
	}
	if (BestField < 0)
	{
		Each.Wait = Hour * 2.0;
		return;
	}
	Each.Plan = BestGood;
	Send(Each, BestField, System);
}

void FSpaceWorld::DecidePatrol(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceFactions& Factions)
{
	const int32 Here = Each.At;
	if (Each.Hurt > 0.5 && !Welcome(Each, Here, Factions))
	{
		Send(Each, NearestFriendly(Each.Faction, Here, System, Factions), System);
		return;
	}
	// Where raiders have been at work lately, among the realm's own places and the fields, and where they are lying in wait.
	TArray<int32> Beat;
	for (const FSpaceField& Rocks : Drifts)
	{
		if (Jumps(StarOf(Rocks.Place), StarOf(Each.Home)) <= 1)
		{
			Beat.Add(Rocks.Place);
		}
	}
	for (const int32 Place : Nearby(Each.Home, 1))
	{
		if (Factions.Owner(Place) == Each.Faction || !Factions.AtWar(Factions.Owner(Place), Each.Faction))
		{
			Beat.Add(Place);
		}
	}
	int32 Best = Each.Home;
	double BestScore = -1.0;
	for (const int32 Place : Beat)
	{
		double Score = Danger(Place, Place) * 2.0 + Chance() * 0.6 + (Factions.Owner(Place) == Each.Faction ? 0.3 : 0.0);
		for (const FSpaceFleet& Other : Ships)
		{
			if (Other.At == Place && Other.State == FSpaceFleet::EState::Working && Factions.AtWar(Other.Faction, Each.Faction))
			{
				Score += 2.0;
			}
		}
		if (Place == Here)
		{
			Score -= 0.4;
		}
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Place;
		}
	}
	Send(Each, Best, System);
}

void FSpaceWorld::DecideRaid(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceFactions& Factions)
{
	const int32 Here = Each.At;
	if (Each.Held() > 0 || Each.Hurt > 0.55)
	{
		Send(Each, Realm(Each.Faction).Capital, System);
		return;
	}
	// Lie in wait where the haulers are going and the patrols are not.
	int32 Best = -1;
	double BestScore = -1.0;
	// (Within a couple of jumps of their haven: a pirate clan's reach is local.)
	TArray<int32> Spots;
	for (const FSpaceField& Rocks : Drifts)
	{
		if (Jumps(StarOf(Rocks.Place), StarOf(Realm(Each.Faction).Capital)) <= 2)
		{
			Spots.Add(Rocks.Place);
		}
	}
	Spots.Append(Nearby(Realm(Each.Faction).Capital, 2));
	for (const int32 Place : Spots)
	{
		double Score = Chance() * 0.8;
		for (const FSpaceFleet& Other : Ships)
		{
			if (IsPirate(Other.Faction))
			{
				continue;
			}
			if ((Other.Kind == FSpaceFleet::EKind::Hauler || Other.Kind == FSpaceFleet::EKind::Miner) && (Other.To == Place || Other.At == Place))
			{
				Score += 0.6 + Other.Held() / 40.0;
			}
			if ((Other.Kind == FSpaceFleet::EKind::Patrol || Other.Kind == FSpaceFleet::EKind::Host) && (Other.To == Place || Other.At == Place))
			{
				Score -= 1.5 * Other.Strength / FMath::Max(Each.Strength, 0.5);
			}
		}
		if (const FSpaceSettlement* Town = Settlement(Place))
		{
			Score -= Town->Garrison * 0.12; // (a strong port is watched)
		}
		if (Score > BestScore && Place != Here)
		{
			BestScore = Score;
			Best = Place;
		}
	}
	Send(Each, Best, System);
}

void FSpaceWorld::DecideHost(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	FSpaceLord* Who = FindLord(Each.Lord);
	const int32 Here = Each.At;
	if (!Who || Who->HeldBy < ESpaceFaction::Count)
	{
		Each.State = FSpaceFleet::EState::Gone;
		return;
	}
	const FSpaceRealm& Mine = Realm(Each.Faction);
	const int32 Refuge = [&]()
	{
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Town.Lord == Who->Id && Factions.Owner(Town.Place) == Each.Faction)
			{
				return Town.Place;
			}
		}
		const int32 Seat = Capital(Each.Faction, Factions);
		return Seat >= 0 ? Seat : NearestFriendly(Each.Faction, Here, System, Factions);
	}();
	// Badly knocked about, or down to a ship: home to mend.
	if (Each.Hurt > 0.55 || Each.Ships < 2)
	{
		if (Here == Refuge)
		{
			Who->RestUntil = Clock + Hour * 8.0;
			Who->Fleet = -1;
			if (FSpaceSettlement* Town = TownAt(Refuge))
			{
				Town->Garrison = FMath::Min(Town->Garrison + Each.Strength * 0.5, Town->GarrisonMax * 1.5);
			}
			Each.State = FSpaceFleet::EState::Gone;
			return;
		}
		Send(Each, Refuge, System);
		return;
	}
	const bool bWar = Mine.Foe < ESpaceFaction::Count && Factions.AtWar(Each.Faction, Mine.Foe);
	if (IsPirate(Each.Faction))
	{
		DecideRaid(Each, System, Factions);
		return;
	}
	// The player's own host goes where it is sent, while the war with that place's holder lasts; stood down, it goes home.
	if (Who->bPlayer && Each.Goal == -2)
	{
		if (Here == Refuge)
		{
			Who->Fleet = -1;
			Who->RestUntil = Clock + Hour * 6.0;
			RealmOf(Each.Faction).Reserve += Each.Strength * 0.6; // (laid up again, what is left of them)
			Each.State = FSpaceFleet::EState::Gone;
			return;
		}
		Send(Each, Refuge, System);
		return;
	}
	if (Who->bPlayer && Each.Goal >= 0 && Factions.AtWar(Factions.Owner(Each.Goal), Each.Faction))
	{
		if (Here == Each.Goal)
		{
			Each.State = FSpaceFleet::EState::Besieging;
			Each.Wait = Hour;
		}
		else
		{
			Send(Each, Each.Goal, System);
		}
		return;
	}
	if (bWar)
	{
		// One of the realm's own places shut in: to its relief, first.
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Factions.Owner(Town.Place) == Each.Faction && UnderSiege(Town.Place))
			{
				Send(Each, Town.Place, System);
				return;
			}
		}
		if (Mine.Target >= 0 && Factions.AtWar(Factions.Owner(Mine.Target), Each.Faction))
		{
			if (Here == Mine.Target)
			{
				Each.State = FSpaceFleet::EState::Besieging;
				Each.Wait = Hour;
			}
			else
			{
				Send(Each, Mine.Target, System);
			}
			return;
		}
	}
	// At peace (or with nothing to take): ride the realm's lanes for a while, then go home and stand down.
	if (++Each.Sold > 4)
	{
		if (Here == Refuge)
		{
			Who->Fleet = -1;
			Who->RestUntil = Clock + Hour * 6.0;
			Each.State = FSpaceFleet::EState::Gone;
			return;
		}
		Send(Each, Refuge, System);
		return;
	}
	DecidePatrol(Each, System, Factions);
}

// --- fights -------------------------------------------------------------------------------------

void FSpaceWorld::Meetings(const FSpaceSystem& System, FSpaceFactions& Factions)
{
	// Where things stand still: at fields, and on the approaches to ports (where raiders lie in wait).
	TArray<int32> Places;
	for (const FSpaceField& Rocks : Drifts)
	{
		Places.Add(Rocks.Place);
	}
	Places.Append(Ports());
	for (const int32 Place : Places)
	{
		TArray<FSpaceFleet*> Here;
		for (FSpaceFleet& Each : Ships)
		{
			const bool bNear = Each.At == Place || (Each.Moving() && ((Each.To == Place && Each.Leg > 0.9) || (Each.From == Place && Each.Leg < 0.1)));
			if (bNear && Each.State != FSpaceFleet::EState::Gone && Each.Shown == 0)
			{
				Here.Add(&Each);
			}
		}
		if (Here.Num() < 2)
		{
			continue;
		}
		// The hunters at this place: raiders lying in wait, patrols and hosts.
		for (FSpaceFleet* Hunter : Here)
		{
			const bool bHunts = Hunter->Kind == FSpaceFleet::EKind::Raider || Hunter->Kind == FSpaceFleet::EKind::Patrol || Hunter->Kind == FSpaceFleet::EKind::Host;
			if (!bHunts || Hunter->State == FSpaceFleet::EState::Gone || Hunter->Ships <= 0)
			{
				continue;
			}
			TArray<FSpaceFleet*> Prey;
			for (FSpaceFleet* Other : Here)
			{
				if (Other != Hunter && Other->State != FSpaceFleet::EState::Gone && Other->Ships > 0 && Foes(Factions, Hunter->Faction, Other->Faction))
				{
					// Ships docked at a port are under its guns: only those at war with its owners take them on there.
					const ESpaceFaction Keeper = Factions.Owner(Place);
					const bool bSheltered = Other->State == FSpaceFleet::EState::Docked && Settlement(Place) && !Foes(Factions, Keeper, Other->Faction);
					if (!bSheltered || (Hunter->Kind == FSpaceFleet::EKind::Host && Factions.AtWar(Hunter->Faction, Keeper)))
					{
						Prey.Add(Other);
					}
				}
			}
			if (Prey.IsEmpty())
			{
				continue;
			}
			// (Not every meeting comes to a fight: raiders pick their moment, and are seen first by some; under a port's
			// guns they seldom dare.)
			double Odds = Hunter->Kind == FSpaceFleet::EKind::Raider ? 0.07 : Hunter->Kind == FSpaceFleet::EKind::Patrol ? 0.2 : 0.3;
			if (const FSpaceSettlement* Port = Settlement(Place); Port && Hunter->Kind == FSpaceFleet::EKind::Raider)
			{
				Odds *= Hunter->Strength * 3.0 / (Hunter->Strength * 3.0 + Port->Garrison);
			}
			if (Galaxy.IsValidIndex(StarOf(Place)))
			{
				const ESpaceSystemState Mood = Galaxy[StarOf(Place)].State;
				const bool bRaider = Hunter->Kind == FSpaceFleet::EKind::Raider;
				Odds *= Mood == ESpaceSystemState::Unrest ? (bRaider ? 1.6 : 1.0) : Mood == ESpaceSystemState::Lockdown ? (bRaider ? 0.5 : 1.5) : 1.0;
			}
			if (Chance() > Odds)
			{
				continue;
			}
			// Whoever is on either side and close by joins in.
			TArray<FSpaceFleet*> A = {Hunter};
			TArray<FSpaceFleet*> B = {Prey[Roll() % Prey.Num()]};
			for (FSpaceFleet* Other : Here)
			{
				if (A.Contains(Other) || B.Contains(Other) || Other->State == FSpaceFleet::EState::Gone)
				{
					continue;
				}
				const bool bForA = Other->Faction == Hunter->Faction || (!Factions.AtWar(Other->Faction, Hunter->Faction) && Factions.AtWar(Other->Faction, B[0]->Faction) && Other->Kind != FSpaceFleet::EKind::Hauler);
				const bool bForB = Other->Faction == B[0]->Faction || (!Factions.AtWar(Other->Faction, B[0]->Faction) && Factions.AtWar(Other->Faction, Hunter->Faction) && Other->Kind != FSpaceFleet::EKind::Hauler);
				if (bForA && !bForB)
				{
					A.Add(Other);
				}
				else if (bForB && !bForA)
				{
					B.Add(Other);
				}
			}
			Fight(A, B, Place, -1, Factions);
			break; // (one fight a place at a time)
		}
	}
	// Out on the lanes: two at war passing close.
	for (FSpaceFleet& One : Ships)
	{
		if (!One.Moving() || One.Shown > 0 || One.Ships <= 0)
		{
			continue;
		}
		for (FSpaceFleet& Two : Ships)
		{
			if (&Two == &One || !Two.Moving() || Two.Shown > 0 || Two.Ships <= 0 || !Foes(Factions, One.Faction, Two.Faction))
			{
				continue;
			}
			const bool bSameWay = One.From == Two.From && One.To == Two.To && FMath::Abs(One.Leg - Two.Leg) < 0.08;
			const bool bMeeting = One.From == Two.To && One.To == Two.From && FMath::Abs(One.Leg - (1.0 - Two.Leg)) < 0.08;
			const bool bEither = One.Kind == FSpaceFleet::EKind::Raider || One.Kind == FSpaceFleet::EKind::Host || One.Kind == FSpaceFleet::EKind::Patrol;
			if ((bSameWay || bMeeting) && bEither && Chance() < 0.25)
			{
				TArray<FSpaceFleet*> A = {&One};
				TArray<FSpaceFleet*> B = {&Two};
				Fight(A, B, One.From, One.To, Factions);
			}
		}
	}
}

void FSpaceWorld::Fight(TArray<FSpaceFleet*>& A, TArray<FSpaceFleet*>& B, const int32 Place, const int32 LaneTo, FSpaceFactions& Factions)
{
	const auto Power = [this](const TArray<FSpaceFleet*>& Side)
	{
		double Sum = 0.0;
		for (const FSpaceFleet* Each : Side)
		{
			const FSpaceLord* Leads = Lord(Each->Lord);
			Sum += Each->Strength * (1.0 - Each->Hurt * 0.6) * (Leads ? 0.85 + Leads->Valour / 300.0 : 1.0);
		}
		return Sum;
	};
	// A besieged port's own guns join in on its side.
	double Guns = 0.0;
	if (FSpaceSettlement* Town = TownAt(Place))
	{
		const ESpaceFaction Owner = Factions.Owner(Place);
		Guns = B.ContainsByPredicate([Owner](const FSpaceFleet* Each) { return Each->Faction == Owner; }) ? Town->Garrison * 0.4 : 0.0;
	}
	const double PowerA = Power(A);
	const double PowerB = Power(B) + Guns;
	const double RollA = PowerA * (0.65 + 0.7 * Chance());
	const double RollB = PowerB * (0.65 + 0.7 * Chance());
	const bool bAWins = RollA >= RollB;
	TArray<FSpaceFleet*>& Winners = bAWins ? A : B;
	TArray<FSpaceFleet*>& Losers = bAWins ? B : A;
	const double Win = FMath::Max(bAWins ? RollA : RollB, 0.01);
	const double Lose = FMath::Max(bAWins ? RollB : RollA, 0.01);
	const double Share = Win / (Win + Lose);
	FSpaceClash Clash;
	Clash.Place = Place;
	Clash.LaneTo = LaneTo;
	Clash.Winner = Winners[0]->Faction;
	Clash.Loser = Losers[0]->Faction;
	// What each side loses: the beaten more, by how badly they were beaten.
	for (FSpaceFleet* Each : Losers)
	{
		const int32 Lost = FMath::Clamp(FMath::CeilToInt32(Each->Ships * FMath::Clamp(Share * 0.75 - 0.1 + 0.2 * Chance(), 0.15, 1.0)), 1, Each->Ships);
		Each->Strength *= static_cast<double>(Each->Ships - Lost) / FMath::Max(Each->Ships, 1);
		Each->Ships -= Lost;
		Each->Hurt = FMath::Min(Each->Hurt + 0.3, 1.0);
		Clash.LoserLost += Lost;
		// Their holds: the winners take what they have room for, the rest is lost in the wrecks.
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			if (Each->Cargo[Good] <= 0)
			{
				continue;
			}
			const int32 Spilt = Each->Ships <= 0 ? Each->Cargo[Good] : FMath::CeilToInt32(Each->Cargo[Good] * (0.4 + 0.4 * Share));
			Each->Cargo[Good] -= Spilt;
			int32 Taken = 0;
			for (FSpaceFleet* Victor : Winners)
			{
				if (Victor->Kind == FSpaceFleet::EKind::Raider || Victor->Kind == FSpaceFleet::EKind::Host)
				{
					const int32 Room = FMath::Max(Victor->Capacity - Victor->Held(), 0);
					const int32 Grab = FMath::Min(Room, Spilt - Taken);
					Victor->Cargo[Good] += Grab;
					Taken += Grab;
				}
			}
		}
		if (Each->Ships <= 0)
		{
			Each->State = FSpaceFleet::EState::Gone;
		}
	}
	for (FSpaceFleet* Each : Winners)
	{
		const int32 Lost = FMath::Min(FMath::FloorToInt32(Each->Ships * (1.0 - Share) * 0.5 + Chance() * 0.6), Each->Ships - 1);
		if (Lost > 0)
		{
			Each->Strength *= static_cast<double>(Each->Ships - Lost) / FMath::Max(Each->Ships, 1);
			Each->Ships -= Lost;
			Clash.WinnerLost += Lost;
		}
		Each->Hurt = FMath::Min(Each->Hurt + 0.12, 1.0);
	}
	// Lords: the victors' name grows; a beaten lord may be taken.
	for (FSpaceFleet* Each : Winners)
	{
		if (FSpaceLord* Who = FindLord(Each->Lord))
		{
			Who->Renown += 12;
			++Who->Battles;
			++Who->Won;
		}
	}
	for (FSpaceFleet* Each : Losers)
	{
		if (FSpaceLord* Who = FindLord(Each->Lord))
		{
			Who->Renown = FMath::Max(Who->Renown - 6, 20);
			++Who->Battles;
			if (Chance() < (Each->Ships <= 0 ? 0.65 : 0.25))
			{
				Captured(*Who, Winners[0]->Faction, Factions);
				Each->State = FSpaceFleet::EState::Gone;
			}
		}
		// The beaten run for safety.
		if (Each->State != FSpaceFleet::EState::Gone && Each->Shown == 0)
		{
			Each->At = Each->At >= 0 ? Each->At : Place;
			Each->Wait = 0.0;
			Each->State = FSpaceFleet::EState::Docked;
			Each->Hurt = FMath::Max(Each->Hurt, 0.6); // (so it heads for home)
		}
	}
	// What it does to the realms: grievance, weariness, and the lane's name.
	Factions.Sour(Clash.Winner, Clash.Loser, -2.0);
	if (Clash.Winner < ESpaceFaction::Count)
	{
		RealmOf(Clash.Loser).Grievance[I(Clash.Winner)] += 6.0 + Clash.LoserLost * 2.0;
	}
	RealmOf(Clash.Loser).Weariness += Clash.LoserLost * 1.5;
	RealmOf(Clash.Winner).Weariness += Clash.WinnerLost * 1.0;
	Lanes.FindOrAdd(LaneKey(Place, LaneTo >= 0 ? LaneTo : Place)) += 1.0 + Clash.LoserLost * 0.3;
	Deed(Place, Clash.Winner, 0.015 + Clash.LoserLost * 0.005);
	Deed(Place, Clash.Loser, -0.01 - Clash.LoserLost * 0.005);
	// The player hears at once when their own freighters are caught.
	for (const FSpaceFleet* Each : Losers)
	{
		if (Each->bPlayers)
		{
			Tell(Each->Ships <= 0 ? FString::Printf(TEXT("YOUR FREIGHTERS (%s) HAVE BEEN LOST AT %s"), *Each->Captain.ToUpper(), *NameOf(Place).ToUpper())
				: FString::Printf(TEXT("YOUR FREIGHTERS (%s) WERE ATTACKED AT %s AND HAVE RUN FOR PORT"), *Each->Captain.ToUpper(), *NameOf(Place).ToUpper()), Clock, Place, Factions);
		}
	}
	const FSpaceFleet* Top = Winners[0];
	const FSpaceFleet* Bottom = Losers[0];
	const FString Where = LaneTo >= 0 && LaneTo != Place ? FString::Printf(TEXT("between %s and %s"), *NameOf(Place), *NameOf(LaneTo)) : FString::Printf(TEXT("at %s"), *NameOf(Place));
	Clash.Line = Top->Kind == FSpaceFleet::EKind::Raider && (Bottom->Kind == FSpaceFleet::EKind::Hauler || Bottom->Kind == FSpaceFleet::EKind::Miner)
		? FString::Printf(TEXT("Red Kites fell on %s %s and took their cargo (%d ships lost)."), *Bottom->Name, *Where, Clash.LoserLost)
		: FString::Printf(TEXT("%s beat %s %s: %d ships lost to %d."), *Top->Name, *Bottom->Name, *Where, Clash.LoserLost, Clash.WinnerLost);
	Clashes.Add(Clash);
}

// --- sieges -----------------------------------------------------------------------------------------

void FSpaceWorld::Sieges(const double Hours, FSpaceFactions& Factions, FSpaceEconomy& Economy)
{
	for (FSpaceSettlement& Town : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		TArray<FSpaceFleet*> Around;
		double Power = 0.0;
		for (FSpaceFleet& Each : Ships)
		{
			if (Each.State == FSpaceFleet::EState::Besieging && Each.At == Town.Place)
			{
				if (!Factions.AtWar(Each.Faction, Owner))
				{
					// (Peace has been made, or the place has changed hands: the siege is over.)
					Each.State = FSpaceFleet::EState::Docked;
					Each.Wait = 0.0;
					continue;
				}
				Around.Add(&Each);
				Power += Each.Strength * (1.0 - Each.Hurt * 0.6);
			}
		}
		if (Around.IsEmpty())
		{
			AlarmsRaised.Remove(Town.Place);
			continue;
		}
		if (const FSpaceLord* Holder = Lord(Town.Lord); Holder && Holder->bPlayer && !AlarmsRaised.Contains(Town.Place))
		{
			AlarmsRaised.Add(Town.Place);
			Alarms.Add(Town.Place);
		}
		// Shut in, the garrison runs down as food and water do; strong enough, and after long enough to make ready,
		// the besiegers storm it.
		if (Town.SiegeSince <= 0.0)
		{
			Town.SiegeSince = Clock;
		}
		const double Hunger = FMath::Max(Town.Short[I(ESpaceGood::Produce)], Town.Short[I(ESpaceGood::Water)]);
		Town.Garrison = FMath::Max(Town.Garrison - Hunger * 0.25 * Hours, 0.0);
		if (Power > Town.Garrison * 1.25 && Clock - Town.SiegeSince > Hour * 8.0)
		{
			const double Blow = Power * (0.04 + 0.05 * Chance()) * Hours;
			Town.Garrison = FMath::Max(Town.Garrison - Blow, 0.0);
			// The walls hit back.
			const double Back = Town.Garrison * 0.05 * Hours * Chance();
			for (FSpaceFleet* Each : Around)
			{
				Each->Hurt = FMath::Min(Each->Hurt + Back / FMath::Max(Power, 1.0), 0.9);
			}
		}
		if (Town.Garrison <= 0.3)
		{
			Fall(Town.Place, Around[0]->Faction, Factions);
			Economy.SetOwner(Town.Place, I(Around[0]->Faction));
			for (FSpaceFleet* Each : Around)
			{
				Each->State = FSpaceFleet::EState::Docked;
				Each->Wait = Hour * 2.0;
			}
			Town.Garrison = FMath::Min(Power * 0.35, Town.GarrisonMax);
		}
	}
}

void FSpaceWorld::Fall(const int32 Place, const ESpaceFaction Taker, FSpaceFactions& Factions)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (!Town)
	{
		return;
	}
	const ESpaceFaction Loser = Factions.Owner(Place);
	FSpaceLord* Old = FindLord(Town->Lord);
	Factions.TakeOver(Place, Taker);
	++TakenCount;
	Town->Prosperity = FMath::Max(Town->Prosperity - 15.0, 5.0);
	Town->Heat += 2.0; // (taken by force: its people remember it a while)
	Town->bCapital = false;
	if (Old)
	{
		Old->Loyalty -= 12.0; // (their ruler let it go)
		Old->Renown = FMath::Max(Old->Renown - 30, 20);
	}
	RealmOf(Loser).Grievance[I(Taker)] += 40.0;
	RealmOf(Loser).Weariness += 15.0;
	Factions.Sour(Taker, Loser, -15.0);
	if (RealmOf(Loser).Capital == Place)
	{
		// The realm's seat has fallen: its court goes to whatever it has left.
		RealmOf(Loser).Capital = -1;
		for (const FSpaceSettlement& Other : Towns)
		{
			if (Factions.Owner(Other.Place) == Loser)
			{
				RealmOf(Loser).Capital = Other.Place;
				TownAt(Other.Place)->bCapital = true;
				break;
			}
		}
	}
	// Whoever led the siege is the likeliest to be given it.
	int32 Leader = -1;
	double Biggest = 0.0;
	for (const FSpaceFleet& Each : Ships)
	{
		if (Each.At == Place && Each.Faction == Taker && Each.Strength > Biggest && Each.Lord > 0)
		{
			Biggest = Each.Strength;
			Leader = Each.Lord;
		}
	}
	Town->Lord = -1;
	Tell(FString::Printf(TEXT("%s has fallen to the %s."), *NameOf(Place), FSpaceFactions::Info(Taker).Name), Clock, Place, Factions);
	Grant(Place, Taker, Leader, Factions);
}

void FSpaceWorld::Grant(const int32 Place, const ESpaceFaction Realm, const int32 Preferred, FSpaceFactions& Factions)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (!Town)
	{
		return;
	}
	// The ruler gives it out: to the lord who took it if they hold nothing, else to the most renowned lord with nothing.
	const auto Holds = [this](const int32 Id)
	{
		int32 Count = 0;
		for (const FSpaceSettlement& Each : Towns)
		{
			Count += Each.Lord == Id ? 1 : 0;
		}
		return Count;
	};
	FSpaceLord* Chosen = nullptr;
	FSpaceLord* Taker = FindLord(Preferred);
	if (Taker && Taker->Faction == Realm && Holds(Taker->Id) == 0)
	{
		Chosen = Taker;
	}
	// A sworn player of good rank and some renown, holding nothing yet, is as good a choice as any lord, and the ruler likes
	// to reward the ones who are seen to fight.
	FSpaceLord* Sworn = FindLord(PlayerId);
	if (Sworn && Sworn->Faction == Realm && Holds(Sworn->Id) == 0 && PlayerRank >= 3 && Renown >= 60 && (!Chosen || Chance() < 0.5))
	{
		Chosen = Sworn;
	}
	for (FSpaceLord& Each : Nobles)
	{
		if (!Chosen && Each.Faction == Realm && !Each.bRuler && Each.HeldBy >= ESpaceFaction::Count && Holds(Each.Id) == 0 && (!Chosen || Each.Renown > Chosen->Renown))
		{
			Chosen = &Each;
		}
	}
	if (!Chosen)
	{
		Chosen = FindLord(this->Realm(Realm).Ruler);
	}
	if (!Chosen)
	{
		return;
	}
	Town->Lord = Chosen->Id;
	Chosen->Loyalty = FMath::Min(Chosen->Loyalty + 18.0, 100.0);
	Chosen->Renown += 25;
	// Those who wanted it and were passed over remember.
	for (FSpaceLord& Each : Nobles)
	{
		if (Each.Faction == Realm && &Each != Chosen && !Each.bRuler && Holds(Each.Id) == 0)
		{
			Each.Loyalty -= 4.0 + Each.Greed / 25.0;
		}
	}
	Tell(Chosen->bPlayer ? FString::Printf(TEXT("YOU ARE GIVEN %s TO HOLD FOR THE %s"), *NameOf(Place).ToUpper(), *FString(FSpaceFactions::Info(Realm).Short).ToUpper())
		: FString::Printf(TEXT("%s is given %s to hold."), *Chosen->Name, *NameOf(Place)), Clock, Place, Factions);
}

// --- lords and realms -----------------------------------------------------------------------------------

void FSpaceWorld::RaiseHost(FSpaceLord& Who, const int32 Place, FSpaceFactions& Factions)
{
	FSpaceRealm& Mine = RealmOf(Who.Faction);
	// As many ships as their name will draw and their purse and the treasury will pay for; part of them from the
	// place's own garrison.
	const int32 Want = FMath::Clamp(2 + Who.Renown / 90, 2, 7);
	int32 Count = 0;
	// Warships the realm has built and laid up go out first, a ship for each point of their strength.
	FSpaceRealm& Laid = RealmOf(Who.Faction);
	while (Count < Want && Laid.Reserve >= 1.0)
	{
		Laid.Reserve -= 1.0;
		++Count;
	}
	for (; Count < Want; ++Count)
	{
		const int32 Cost = 600;
		if (Who.Purse >= Cost)
		{
			Who.Purse -= Cost;
		}
		else if (Mine.Treasury >= Cost * 2)
		{
			Mine.Treasury -= Cost;
		}
		else
		{
			break;
		}
	}
	if (FSpaceSettlement* Town = TownAt(Place))
	{
		const int32 Spare = FMath::FloorToInt32(FMath::Max(Town->Garrison - Town->GarrisonMax * 0.5, 0.0));
		const int32 Drawn = FMath::Min(Spare, 2);
		Town->Garrison -= Drawn;
		Count += Drawn;
	}
	if (Count < 2)
	{
		return;
	}
	FSpaceFleet& Host = NewFleet(IsPirate(Who.Faction) ? FSpaceFleet::EKind::Raider : FSpaceFleet::EKind::Host, Who.Faction, Place, Count);
	if (IsPirate(Who.Faction))
	{
		Host.Kind = FSpaceFleet::EKind::Host;
		Host.Strength = Count * 1.1;
	}
	Host.Lord = Who.Id;
	Host.Name = Who.bPlayer ? FString(TEXT("Your host")) : FString::Printf(TEXT("%s's host"), *Who.Name);
	Host.Captain = Who.Name;
	Host.Wait = 0.0;
	Who.Fleet = Host.Id;
}

void FSpaceWorld::Captured(FSpaceLord& Who, const ESpaceFaction By, FSpaceFactions& Factions)
{
	Who.HeldBy = By;
	Who.HeldAt = Capital(By, Factions);
	Who.Fleet = -1;
	Who.FreeAt = Clock + Day * (2.0 + 2.0 * Chance());
	Who.Ransom = 1500 + Who.Renown * 8 + (Who.bRuler ? 4000 : 0);
	RealmOf(Who.Faction).Grievance[I(By)] += 15.0;
	Tell(FString::Printf(TEXT("%s has been taken by the %s, and is held for %d cr."), *Who.Name, FSpaceFactions::Info(By).Short, Who.Ransom), Clock, Who.HeldAt, Factions);
}

void FSpaceWorld::Defect(FSpaceLord& Who, const ESpaceFaction To, FSpaceFactions& Factions)
{
	const ESpaceFaction From = Who.Faction;
	Who.Faction = To;
	Who.Loyalty = 35.0;
	Who.Name = Who.Name.Replace(I(From) < 5 ? LocalLord[I(From)] : KindLord[static_cast<int32>(Realm(From).Kind)],
		I(To) < 5 ? LocalLord[I(To)] : KindLord[static_cast<int32>(Realm(To).Kind)]);
	if (FSpaceFleet* Host = FindFleet(Who.Fleet))
	{
		Host->Faction = To;
	}
	Tell(FString::Printf(TEXT("%s has left the %s for the %s."), *Who.Name, FSpaceFactions::Info(From).Short, FSpaceFactions::Info(To).Short), Clock, -1, Factions);
	// And takes what they hold with them.
	for (FSpaceSettlement& Town : Towns)
	{
		if (Town.Lord == Who.Id && Factions.Owner(Town.Place) == From)
		{
			Factions.TakeOver(Town.Place, To);
			++TakenCount;
			RealmOf(From).Grievance[I(To)] += 30.0;
			Tell(FString::Printf(TEXT("%s goes over to the %s with them."), *NameOf(Town.Place), FSpaceFactions::Info(To).Short), Clock, Town.Place, Factions);
		}
	}
	Factions.Sour(From, To, -10.0);
}

void FSpaceWorld::Politics(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	// Each realm at war picks the enemy place its lords are to take: the weakest-held it can reach.
	for (int32 Index = 0; Index < FactionCount; ++Index)
	{
		FSpaceRealm& Mine = Realms[Index];
		const ESpaceFaction Me = static_cast<ESpaceFaction>(Index);
		if (!MakesWar(Me))
		{
			continue;
		}
		ESpaceFaction Foe = ESpaceFaction::None;
		double BestScore = -1.0;
		int32 Target = -1;
		for (const FSpaceSettlement& Town : Towns)
		{
			const ESpaceFaction Owner = Factions.Owner(Town.Place);
			if (Owner == Me || Owner >= ESpaceFaction::Count || IsPirate(Owner) || !Factions.AtWar(Me, Owner) || Town.Kind == ESpaceTownKind::Haven)
			{
				continue;
			}
			// Weakly held, worth having, and lost to them not long ago: all make it a better target.
			const bool bOurs = Factions.Hold(Town.Place) && Factions.Hold(Town.Place)->Rival == Me;
			const double Score = (Town.Population * 0.5 + Town.Prosperity * 0.3) / (Town.Garrison + 2.0) * (bOurs ? 1.8 : 1.0) * (Town.Place == Mine.Target ? 1.3 : 1.0);
			if (Score > BestScore)
			{
				BestScore = Score;
				Target = Town.Place;
				Foe = Owner;
			}
		}
		if (Target != Mine.Target && Target >= 0)
		{
			if (AllowDailyNews(this, Economy.Day(), 1, Index, Target, 0))
			{
				Tell(FString::Printf(TEXT("The %s are gathering against %s."), FSpaceFactions::Info(Me).Short, *NameOf(Target)), Clock, Target, Factions);
			}
		}
		Mine.Target = Target;
		Mine.Foe = Foe;
	}
	// A sworn player of rank, with renown and no land, is in time given some by their ruler (about half a day on, once
	// earned): a place the ruler holds themself, not their seat, if the realm has one.
	if (const FSpaceLord* Me = Lord(PlayerId); Me && Me->Faction < ESpaceFaction::Count && PlayerRank >= 4 && Renown >= 120 && Chance() < 0.08)
	{
		const bool bLanded = Towns.ContainsByPredicate([this](const FSpaceSettlement& Each) { return Each.Lord == PlayerId; });
		for (FSpaceSettlement& Town : Towns)
		{
			if (!bLanded && Factions.Owner(Town.Place) == Me->Faction && Town.Lord == Realm(Me->Faction).Ruler && !Town.bCapital)
			{
				Town.Lord = -1;
				Grant(Town.Place, Me->Faction, PlayerId, Factions);
				break;
			}
		}
	}
	// Each lord: freed if their time is up; otherwise out with a host when there is fighting to be done.
	for (FSpaceLord& Who : Nobles)
	{
		if (Who.HeldBy < ESpaceFaction::Count)
		{
			if (Clock >= Who.FreeAt)
			{
				Tell(FString::Printf(TEXT("%s has got free of the %s."), *Who.Name, FSpaceFactions::Info(Who.HeldBy).Short), Clock, -1, Factions);
				Who.HeldBy = ESpaceFaction::None;
				Who.HeldAt = -1;
				Who.RestUntil = Clock + Hour * 6.0;
			}
			continue;
		}
		if (Who.Fleet > 0 && !FindFleet(Who.Fleet))
		{
			Who.Fleet = -1;
		}
		if (Who.Fleet > 0 || Clock < Who.RestUntil)
		{
			continue;
		}
		const FSpaceRealm& Mine = Realm(Who.Faction);
		int32 Seat = -1;
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Town.Lord == Who.Id && Factions.Owner(Town.Place) == Who.Faction && !UnderSiege(Town.Place))
			{
				Seat = Town.Place;
			}
		}
		Seat = Seat >= 0 ? Seat : Capital(Who.Faction, Factions);
		if (Seat < 0 || (UnderSiege(Seat) && !IsPirate(Who.Faction)))
		{
			continue;
		}
		const bool bWar = Mine.Target >= 0;
		const bool bKites = IsPirate(Who.Faction);
		if (!bKites && !MakesWar(Who.Faction))
		{
			continue; // (a corporation's or a guild's people run its business; they do not ride out)
		}
		// At war every lord rides; at peace, now and then, to show the colours along the lanes.
		const double Wish = bWar ? 0.6 : bKites ? 0.1 : 0.015 + Who.Valour / 5000.0;
		if (Chance() < Wish)
		{
			RaiseHost(Who, Seat, Factions);
		}
	}
}

void FSpaceWorld::Daily(FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	// Taxes, and the lords' share of what their fiefs pay.
	for (FSpaceSettlement& Town : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		if (Owner >= ESpaceFaction::Count)
		{
			continue;
		}
		const int32 Tax = FMath::RoundToInt32(Town.Population * Town.Prosperity / 100.0 * 40.0);
		FSpaceLord* Holder = FindLord(Town.Lord);
		const int32 Share = Holder && !Holder->bRuler ? HolderShare(Town) : 0;
		RealmOf(Owner).Treasury += Tax - Share;
		if (Holder && Holder->bPlayer && Holder->Faction == Owner)
		{
			// (A spouse sees to the player's lands while they are away: a little more comes in.)
			Income += PlayerSpouse > 0 ? FMath::RoundToInt32(Share * 1.15) : Share;
		}
		else if (Holder)
		{
			Holder->Purse += Share;
		}
	}
	// The Kites live on more than what they take on the lanes: smuggling, protection, the back doors of every port.
	for (FSpaceRealm& Each : Realms)
	{
		Each.Treasury += Each.Kind == ESpacePolity::Pirates ? 1800 : 0;
	}
	// A member world owes its government a tenth of what it takes in.
	for (const FSpaceSettlement& Town : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		const ESpaceFaction Liege = Realm(Owner).Liege;
		if (Liege < ESpaceFaction::Count)
		{
			const int32 Tribute = FMath::RoundToInt32(Town.Population * Town.Prosperity / 100.0 * 4.0);
			RealmOf(Owner).Treasury -= Tribute;
			RealmOf(Liege).Treasury += Tribute;
		}
	}
	// Realms with money to spare build: more of whatever works at their places make what the system is shortest of.
	Invest(Economy, Factions);
	// Companies' works at others' places pay them their share (SpaceCorporation.cpp).
	PayHoldings(Economy, Factions);
	Rivals(Factions);
	// Lords: what they think of the player, and what they would have of them (SpaceLords.cpp).
	LordsDaily(Economy, Factions);
	// Their houses: feasts, and the marriages made at them (SpaceHouses.cpp).
	HousesDaily(Economy, Factions);
	// What befalls places: outbreaks, accidents, harvests, finds (SpaceEvents.cpp).
	Events(Economy, Factions);
	// Upkeep of the ships out, and the traders' takings.
	for (FSpaceFleet& Each : Ships)
	{
		FSpaceRealm& Mine = RealmOf(Each.Faction);
		if (Each.Kind == FSpaceFleet::EKind::Hauler || Each.Kind == FSpaceFleet::EKind::Miner)
		{
			if (Each.Purse > 9000)
			{
				Mine.Treasury += Each.Purse - 6000;
				Each.Purse = 6000;
			}
			else if (Each.Purse < 1500 && Mine.Treasury > 4000)
			{
				Mine.Treasury -= 2500;
				Each.Purse += 2500;
			}
		}
		else if (Each.Kind != FSpaceFleet::EKind::Raider)
		{
			Mine.Treasury -= Each.Ships * 45;
		}
	}
	// A power growing rich on trade puts it into more freighters (as far as a yard can build them: see Replace).
	for (FSpaceRealm& Each : Realms)
	{
		int32 Have = 0;
		for (const FSpaceFleet& Fleet : Ships)
		{
			Have += Fleet.Faction == Each.Faction && Fleet.Kind == FSpaceFleet::EKind::Hauler && Fleet.State != FSpaceFleet::EState::Gone ? 1 : 0;
		}
		if (Each.Kind != ESpacePolity::Pirates && Each.Capital >= 0 && Each.Treasury > 60000 && Each.Haulers < 10 && Have >= Each.Haulers && Chance() < 0.4)
		{
			++Each.Haulers;
		}
	}
	// Warships for those who need them: navies at war, the Commonwealth always.
	Arm(Factions);
	// Who has sway where, and what each system is going through.
	Sway(Economy, Factions);
	// What the people think of it all, and the underground (SpaceUnderground.cpp).
	Underground(Economy, Factions);
	// The player's freighters: their crews are paid, and what they have made beyond their working purse is sent home.
	for (FSpaceFleet& Each : Ships)
	{
		if (!Each.bPlayers || Each.State == FSpaceFleet::EState::Gone)
		{
			continue;
		}
		Each.Purse -= Each.Ships * 80;
		if (Each.Purse > 3000)
		{
			Income += Each.Purse - 3000;
			Each.Earned += Each.Purse - 3000;
			Each.Purse = 3000;
		}
	}
	// Ships lost are made good, where there is money and a yard with the metal for them.
	for (int32 Index = 0; Index < FactionCount; ++Index)
	{
		Replace(static_cast<ESpaceFaction>(Index), Economy, Factions);
	}
	// And independents come in from elsewhere to take the place of those lost, where a port will have them.
	int32 Free = 0;
	for (const FSpaceFleet& Each : Ships)
	{
		Free += Each.Faction == ESpaceFaction::None && Each.State != FSpaceFleet::EState::Gone ? 1 : 0;
	}
	if (Free < 12 && Chance() < 0.6)
	{
		// (Half of them in Helion, half at the Core's exchanges.)
		int32 InHelion = 0;
		for (const FSpaceFleet& Each : Ships)
		{
			InHelion += Each.Faction == ESpaceFaction::None && Each.State != FSpaceFleet::EState::Gone && StarOf(Each.Home) == Home ? 1 : 0;
		}
		int32 Exchange = -1;
		for (const FSpaceSettlement& Town : Towns)
		{
			Exchange = Town.Kind == ESpaceTownKind::Trade && Exchange < 0 ? Town.Place : Exchange;
		}
		const int32 Base = InHelion < 6 && TownAt(FSpaceSystem::Station) ? FSpaceSystem::Station : Exchange;
		if (Base >= 0)
		{
			NewFleet(FSpaceFleet::EKind::Hauler, ESpaceFaction::None, Base, 2);
		}
	}
	// The realms: war, peace, and how their lords feel about it all.
	for (int32 A = 0; A < FactionCount; ++A)
	{
		FSpaceRealm& Mine = Realms[A];
		const ESpaceFaction Me = static_cast<ESpaceFaction>(A);
		Mine.Weariness = FMath::Max(Mine.Weariness * 0.9 - (Mine.Target < 0 ? 3.0 : 0.0), 0.0);
		for (int32 B = 0; B < FactionCount; ++B)
		{
			Mine.Grievance[B] *= 0.85;
		}
		if (!MakesWar(Me))
		{
			continue;
		}
		const auto Strength = [this, &Factions](const ESpaceFaction Who)
		{
			double Sum = 0.0;
			for (const FSpaceSettlement& Town : Towns)
			{
				Sum += Factions.Owner(Town.Place) == Who ? Town.Garrison + Town.Population * 0.1 : 0.0;
			}
			for (const FSpaceLord& Lord : Nobles)
			{
				Sum += Lord.Faction == Who && Lord.HeldBy >= ESpaceFaction::Count ? 2.0 + Lord.Renown / 90.0 : 0.0;
			}
			return Sum + Realm(Who).Treasury / 3000.0;
		};
		for (int32 B = A + 1; B < FactionCount; ++B)
		{
			const ESpaceFaction Them = static_cast<ESpaceFaction>(B);
			// (Only those who can make war or peace do: not pirates, corporations or guilds, and no member state against its
			// own government or another of its members.)
			if (!MakesWar(Them) || Mine.Liege == Them || Realm(Them).Liege == Me || (Mine.Liege < ESpaceFaction::Count && Mine.Liege == Realm(Them).Liege))
			{
				continue;
			}
			FSpaceRealm& Theirs = Realms[B];
			const FSpaceLord* MyRuler = Lord(Mine.Ruler);
			const FSpaceLord* TheirRuler = Lord(Theirs.Ruler);
			int32 Wars = 0;
			for (int32 C = 0; C < FactionCount; ++C)
			{
				Wars += C != A && MakesWar(static_cast<ESpaceFaction>(C)) && Factions.AtWar(Me, static_cast<ESpaceFaction>(C)) ? 1 : 0;
			}
			if (!Factions.AtWar(Me, Them))
			{
				// Peace mends, slowly, toward how the two have always got on.
				Factions.Sour(Me, Them, 0.8);
				if (Economy.Now() < Factions.TruceUntil(Me, Them))
				{
					continue;
				}
				// Who would start one: a greedy ruler, a stronger realm, an old grievance, an old dislike.
				const double Odds = Strength(Me) / FMath::Max(Strength(Them), 1.0);
				// (Houses joined by marriage make war on each other less readily.)
				const double Wish = -Factions.Between(Me, Them) * 0.5 + Mine.Grievance[B] * 0.8 + (MyRuler ? MyRuler->Greed * 0.25 : 10.0) + (Odds - 1.0) * 25.0
					- Mine.Weariness - Wars * 30.0 - Ties(Me, Them) * 15.0;
				if (Clock > Day * 2.0 && Wish > 65.0 + Chance() * 30.0)
				{
					Factions.DeclareWar(Me, Them, Economy.Now());
					Tell(FString::Printf(TEXT("The %s have declared war on the %s."), FSpaceFactions::Info(Me).Name, FSpaceFactions::Info(Them).Name), Clock, -1, Factions);
					Mine.Grievance[B] = 0.0;
				}
			}
			else
			{
				Factions.Sour(Me, Them, -0.5);
				// Enough: when one side is weary, or both are, and no grievance is fresh.
				const double Days = (Economy.Now() - Factions.WarSince(Me, Them)) / Day;
				const double MineDone = Mine.Weariness + Days * 6.0 - Mine.Grievance[B] * 0.5 + (MyRuler ? MyRuler->Honour * 0.2 : 0.0);
				const double TheirsDone = Theirs.Weariness + Days * 6.0 - Theirs.Grievance[A] * 0.5 + (TheirRuler ? TheirRuler->Honour * 0.2 : 0.0);
				if ((MineDone > 45.0 && TheirsDone > 45.0) || MineDone > 85.0 || TheirsDone > 85.0)
				{
					Factions.MakePeace(Me, Them, Economy.Now(), Day * 3.0);
					Tell(FString::Printf(TEXT("The %s and the %s have made peace."), FSpaceFactions::Info(Me).Name, FSpaceFactions::Info(Them).Name), Clock, -1, Factions);
					// Captives are given back.
					for (FSpaceLord& Who : Nobles)
					{
						if ((Who.Faction == Me && Who.HeldBy == Them) || (Who.Faction == Them && Who.HeldBy == Me))
						{
							Who.HeldBy = ESpaceFaction::None;
							Who.HeldAt = -1;
						}
					}
					Mine.Weariness *= 0.5;
					Theirs.Weariness *= 0.5;
				}
			}
		}
	}
	// The lords: those with land settle into it; those without grow restless; some ransom their own; the coldest leave.
	for (FSpaceLord& Who : Nobles)
	{
		if (Who.bRuler || Who.bPlayer)
		{
			continue;
		}
		Who.Fiefs = 0;
		for (const FSpaceSettlement& Town : Towns)
		{
			Who.Fiefs += Town.Lord == Who.Id ? 1 : 0;
		}
		const bool bExiled = Capital(Who.Faction, Factions) < 0 && !IsPirate(Who.Faction);
		Who.Loyalty = FMath::Clamp(Who.Loyalty + (Who.Fiefs > 0 ? 1.0 : -0.5 - Who.Greed / 200.0) - (bExiled ? 8.0 : 0.0) - Realm(Who.Faction).Weariness * 0.02, -100.0, 100.0);
		if (Who.HeldBy < ESpaceFaction::Count)
		{
			// Their ruler may buy them back.
			FSpaceRealm& Mine = RealmOf(Who.Faction);
			if (Mine.Treasury > Who.Ransom * 2 && Chance() < 0.35)
			{
				Mine.Treasury -= Who.Ransom;
				RealmOf(Who.HeldBy).Treasury += Who.Ransom;
				Tell(FString::Printf(TEXT("The %s have paid %d cr for %s."), FSpaceFactions::Info(Who.Faction).Short, Who.Ransom, *Who.Name), Clock, -1, Factions);
				Who.HeldBy = ESpaceFaction::None;
				Who.HeldAt = -1;
				Who.Loyalty += 10.0;
			}
			continue;
		}
		if (IsPirate(Who.Faction) || Who.Loyalty > -35.0 || Chance() > 0.4)
		{
			continue;
		}
		// Where would they go? A realm that has land to give, or that is at war with their own and would welcome them.
		ESpaceFaction Best = ESpaceFaction::None;
		double BestPull = 0.0;
		for (int32 Index = 0; Index < FactionCount; ++Index)
		{
			const ESpaceFaction To = static_cast<ESpaceFaction>(Index);
			if (To == Who.Faction || !MakesWar(To) || Capital(To, Factions) < 0)
			{
				continue;
			}
			const FSpaceLord* Wed = Lord(Who.Spouse);
			const double Pull = 20.0 + (Factions.AtWar(To, Who.Faction) ? 25.0 : 0.0) + Factions.Between(To, Who.Faction) * -0.2 + Chance() * 20.0
				+ (Wed && Wed->Faction == To ? 30.0 : 0.0); // (to the realm they married into)
			if (Pull > BestPull)
			{
				BestPull = Pull;
				Best = To;
			}
		}
		if (Best < ESpaceFaction::Count)
		{
			Defect(Who, Best, Factions);
		}
	}
}

void FSpaceWorld::Replace(const ESpaceFaction Faction, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	FSpaceRealm& Mine = RealmOf(Faction);
	const TPair<FSpaceFleet::EKind, int32> Quotas[] = {{FSpaceFleet::EKind::Hauler, Mine.Haulers}, {FSpaceFleet::EKind::Miner, Mine.Miners},
		{FSpaceFleet::EKind::Patrol, Mine.Patrols}, {FSpaceFleet::EKind::Raider, Mine.Raiders}};
	for (const TPair<FSpaceFleet::EKind, int32>& Quota : Quotas)
	{
		int32 Have = 0;
		for (const FSpaceFleet& Each : Ships)
		{
			Have += Each.Faction == Faction && Each.Kind == Quota.Key && Each.State != FSpaceFleet::EState::Gone ? 1 : 0;
		}
		if (Have >= Quota.Value)
		{
			continue;
		}
		if (IsPirate(Faction))
		{
			// Raiders find ships the way raiders do.
			if (Mine.Treasury >= 1200 && Mine.Capital >= 0)
			{
				Mine.Treasury -= 1200;
				NewFleet(Quota.Key, Faction, Mine.Capital, 2);
			}
			continue;
		}
		// Small craft are made good at the realm's own places when the metal for them is there (any port can fit out a pair
		// of haulers); otherwise they are ordered from the great yards.
		int32 Cost = Quota.Key == FSpaceFleet::EKind::Patrol ? 3500 : 3000;
		if (Mine.Treasury < Cost + 1500)
		{
			continue;
		}
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Factions.Owner(Town.Place) != Faction || UnderSiege(Town.Place))
			{
				continue;
			}
			FSpaceStock* Metal = StockOf(Economy, Town.Place, ESpaceGood::Alloys);
			FSpaceStock* Parts = StockOf(Economy, Town.Place, ESpaceGood::Machinery);
			FSpaceStock* Chips = StockOf(Economy, Town.Place, ESpaceGood::Electronics);
			if (Metal && Parts && Chips && Metal->Stock >= 8.0 && Parts->Stock >= 4.0 && Chips->Stock >= 1.5)
			{
				Metal->Stock -= 8.0;
				Parts->Stock -= 4.0;
				Chips->Stock -= 1.5;
				Mine.Treasury -= Cost;
				NewFleet(Quota.Key, Faction, Town.Place, 2);
				Cost = 0;
				break;
			}
		}
		if (Cost > 0)
		{
			const FSpaceOrder::EClass Class = Quota.Key == FSpaceFleet::EKind::Patrol ? FSpaceOrder::EClass::Patrol : FSpaceOrder::EClass::Freighters;
			const uint8 Makes = static_cast<uint8>(Quota.Key);
			const bool bOnOrder = Book.ContainsByPredicate([Faction, Class, Makes](const FSpaceOrder& Each) { return Each.Buyer == Faction && Each.Class == Class && Each.Fleet == Makes; });
			if (!bOnOrder)
			{
				Order(Faction, Class, Factions, Quota.Key);
			}
		}
	}
}

void FSpaceWorld::Invest(FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	// How short the system is of each good: its price over its base, on average, where it is traded.
	double Want[GoodCount] = {};
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		int32 Count = 0;
		for (const FSpaceSettlement& Town : Towns)
		{
			if (StockOf(Economy, Town.Place, static_cast<ESpaceGood>(Good)))
			{
				Want[Good] += PriceOf(Economy, Town.Place, static_cast<ESpaceGood>(Good)) / FSpaceEconomy::Good(static_cast<ESpaceGood>(Good)).BasePrice;
				++Count;
			}
		}
		Want[Good] /= FMath::Max(Count, 1);
	}
	for (int32 Index = 0; Index < FactionCount; ++Index)
	{
		const ESpaceFaction Me = static_cast<ESpaceFaction>(Index);
		FSpaceRealm& Mine = Realms[Index];
		const int32 Cost = 9000;
		for (int32 Project = 0; Project < 3; ++Project)
		{
		if (IsPirate(Me) || Me == PlayerCorp || Mine.Treasury < Cost * (3 + Project * 3))
		{
			break; // (the player's company spends its money as the player says)
		}
		// The best of its places' works to enlarge: what they make most wanted, where they are not shut in. (Only works a
		// place already has: a farm town does not take to smelting.)
		double Best = 1.15;
		FSpaceSettlement* Where = nullptr;
		int32 Kind = -1;
		for (FSpaceSettlement& Town : Towns)
		{
			if (Factions.Owner(Town.Place) != Me || UnderSiege(Town.Place))
			{
				continue;
			}
			for (int32 Works = 0; Works < WorksCount; ++Works)
			{
				if (Town.Works[Works] > 0.0 && Town.Works[Works] < 30.0 && Want[I(Infos[Works].Out)] > Best)
				{
					Best = Want[I(Infos[Works].Out)];
					Where = &Town;
					Kind = Works;
				}
			}
		}
		if (!Where)
		{
			// Nothing short: a stronger garrison instead, if there is a war on.
			if (Mine.Target >= 0)
			{
				for (FSpaceSettlement& Town : Towns)
				{
					if (Factions.Owner(Town.Place) == Me && Town.GarrisonMax < 60.0)
					{
						Town.GarrisonMax += 3.0;
						Mine.Treasury -= 5000;
						break;
					}
				}
			}
			break;
		}
		// The building takes metal and parts, from the place's own stores where they are there.
		FSpaceStock* Metal = StockOf(Economy, Where->Place, ESpaceGood::Alloys);
		FSpaceStock* Parts = StockOf(Economy, Where->Place, ESpaceGood::Machinery);
		const bool bStores = Metal && Parts && Metal->Stock >= 6.0 && Parts->Stock >= 3.0;
		if (bStores)
		{
			Metal->Stock -= 6.0;
			Parts->Stock -= 3.0;
		}
		Mine.Treasury -= bStores ? Cost : Cost * 2;
		Where->Works[Kind] += FMath::Max(Where->Works[Kind] * 0.15, 0.5);
		if (AllowDailyNews(this, Economy.Day(), 2, Index, Where->Place, Kind))
		{
			Tell(FString::Printf(TEXT("The %s are enlarging the %s at %s."), FSpaceFactions::Info(Me).Short, *FString(Infos[Kind].Name).ToLower(), *NameOf(Where->Place)), Clock,
				Where->Place, Factions);
		}
		Want[I(Infos[Kind].Out)] *= 0.85; // (one project at a time for any one good)
		}
	}
}

// --- the player ---------------------------------------------------------------------------------

void FSpaceWorld::SetShown(const int32 FleetId, const int32 Count)
{
	if (FSpaceFleet* Each = FindFleet(FleetId))
	{
		Each->Shown = Count;
	}
}

ESpaceFaction FSpaceWorld::PirateClanIn(const int32 Star) const
{
	for (const FSpaceFleet& Each : Ships)
	{
		if (IsPirate(Each.Faction) && Each.Ships > 0 && Each.State != FSpaceFleet::EState::Gone && (StarOf(Each.At) == Star || (Each.Moving() && StarOf(Each.To) == Star)))
		{
			return Each.Faction;
		}
	}
	for (const FSpaceSettlement& Town : Towns)
	{
		if (Town.Star == Star && Town.Kind == ESpaceTownKind::Haven && Town.Native < ESpaceFaction::Count && IsPirate(Town.Native))
		{
			return Town.Native;
		}
	}
	return ESpaceFaction::None;
}

void FSpaceWorld::SupplyDelivered(const FSpaceJobResult& Result, FSpaceEconomy& Economy)
{
	// What the player has carried in goes into the place's stores: relief to its people, parts to its yard's slips.
	const bool bRelief = Result.WorldKey >= 100000 && Result.WorldKey < 200000;
	const bool bSlips = Result.WorldKey >= 600000 && Result.WorldKey < 700000;
	if (!Result.bDone || Result.Kind != FSpaceJob::EKind::Supply || !(bRelief || bSlips) || Result.Tonnes <= 0)
	{
		return;
	}
	const int32 Good = (Result.WorldKey - (bRelief ? 100000 : 600000)) % 32;
	if (FSpaceStock* There = Good < GoodCount ? StockOf(Economy, Result.Place, static_cast<ESpaceGood>(Good)) : nullptr)
	{
		There->Stock += Result.Tonnes;
	}
}

void FSpaceWorld::GarrisonLost(const int32 Place, const bool bByPlayer, FSpaceFactions& Factions)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (!Town || Town->Garrison <= 0.0)
	{
		return;
	}
	Town->Garrison = FMath::Max(Town->Garrison - 1.0, 0.0);
	const ESpaceFaction Owner = Factions.Owner(Place);
	if (Owner < ESpaceFaction::Count)
	{
		RealmOf(Owner).Weariness += 1.0;
	}
	if (bByPlayer)
	{
		AddRenown(5);
	}
	if (Town->Garrison <= 0.3)
	{
		Tell(FString::Printf(TEXT("The last of %s's garrison has been shot down over it: it cannot hold out."), *NameOf(Place)), Clock, Place, Factions);
	}
}

void FSpaceWorld::SetBesieging(const int32 FleetId, const int32 Place)
{
	if (FSpaceFleet* Each = FindFleet(FleetId))
	{
		Each->At = Each->From = Each->To = Place;
		Each->State = FSpaceFleet::EState::Besieging;
		Each->Wait = 0.0;
	}
}

void FSpaceWorld::ShipLost(const int32 FleetId, const bool bByPlayer, FSpaceFactions& Factions)
{
	FSpaceFleet* Each = FindFleet(FleetId);
	if (!Each || Each->Ships <= 0)
	{
		return;
	}
	// Its share of the cargo goes down with it.
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		Each->Cargo[Good] -= Each->Cargo[Good] / Each->Ships;
	}
	Each->Strength *= static_cast<double>(Each->Ships - 1) / Each->Ships;
	--Each->Ships;
	Each->Hurt = FMath::Min(Each->Hurt + 0.2, 1.0);
	RealmOf(Each->Faction).Weariness += 1.5;
	Deed(Each->Moving() ? Each->To : Each->At, Each->Faction, -0.03);
	if (bByPlayer)
	{
		AddRenown(Each->Lord > 0 ? 8 : 4);
	}
	if (bByPlayer && !IsPirate(Each->Faction))
	{
		RealmOf(Each->Faction).Grievance[I(Factions.Member() < ESpaceFaction::Count ? Factions.Member() : ESpaceFaction::Kites)] += 4.0; // (a pilot of no colours: put down to raiders)
	}
	if (Each->Ships <= 0)
	{
		Each->State = FSpaceFleet::EState::Gone;
		if (FSpaceLord* Who = FindLord(Each->Lord))
		{
			Who->Fleet = -1;
			if (bByPlayer && Factions.Member() < ESpaceFaction::Count && Factions.AtWar(Factions.Member(), Who->Faction))
			{
				Captured(*Who, Factions.Member(), Factions);
			}
		}
	}
}

bool FSpaceWorld::PayRansom(const int32 LordId, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	FSpaceLord* Who = FindLord(LordId);
	const int32 Price = Who ? RansomFor(*Who) : 0;
	if (!Who || Who->HeldBy >= ESpaceFaction::Count || !Economy.Spend(Price))
	{
		return false;
	}
	RealmOf(Who->HeldBy).Treasury += Price;
	Tell(FString::Printf(TEXT("%s is free: a pilot paid the %s %d cr for them."), *Who->Name, FSpaceFactions::Info(Who->HeldBy).Short, Price), Clock, -1, Factions);
	Who->HeldBy = ESpaceFaction::None;
	Who->HeldAt = -1;
	Who->Opinion = FMath::Min(Who->Opinion + 45.0, 100.0);
	Factions.Adjust(Who->Faction, 6.0, TEXT("you paid a lord's ransom"));
	return true;
}

void FSpaceWorld::Befriend(const int32 LordId, const double By)
{
	if (FSpaceLord* Who = FindLord(LordId))
	{
		Who->Opinion = FMath::Clamp(Who->Opinion + By, -100.0, 100.0);
	}
}

void FSpaceWorld::ForceWar(const ESpaceFaction A, const ESpaceFaction B, FSpaceFactions& Factions)
{
	Factions.DeclareWar(A, B, Clock);
	Tell(FString::Printf(TEXT("The %s have declared war on the %s."), FSpaceFactions::Info(A).Name, FSpaceFactions::Info(B).Name), Clock, -1, Factions);
}

// --- keeping ----------------------------------------------------------------------------------------

TSharedRef<FJsonObject> FSpaceWorld::Save() const
{
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	const auto Numbers = [](const double* Values, const int32 Count)
	{
		TArray<TSharedPtr<FJsonValue>> List;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			List.Add(MakeShared<FJsonValueNumber>(Values[Index]));
		}
		return List;
	};
	Out->SetNumberField(TEXT("clock"), Clock);
	Out->SetNumberField(TEXT("day"), DayDone);
	Out->SetNumberField(TEXT("next_fleet"), NextFleet);
	Out->SetNumberField(TEXT("next_lord"), NextLord);
	Out->SetNumberField(TEXT("dice"), static_cast<double>(Dice));
	TArray<TSharedPtr<FJsonValue>> TownList;
	for (const FSpaceSettlement& Town : Towns)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("place"), Town.Place);
		Each->SetNumberField(TEXT("people"), Town.Population);
		Each->SetNumberField(TEXT("prosperity"), Town.Prosperity);
		Each->SetNumberField(TEXT("garrison"), Town.Garrison);
		Each->SetNumberField(TEXT("garrison_max"), Town.GarrisonMax);
		Each->SetNumberField(TEXT("lord"), Town.Lord);
		Each->SetBoolField(TEXT("capital"), Town.bCapital);
		Each->SetNumberField(TEXT("tax"), Town.Tax);
		Each->SetArrayField(TEXT("works"), Numbers(Town.Works, WorksCount));
		Each->SetNumberField(TEXT("sick_until"), Town.SickUntil);
		Each->SetNumberField(TEXT("plenty_until"), Town.PlentyUntil);
		Each->SetStringField(TEXT("sickness"), Town.Sickness);
		Each->SetArrayField(TEXT("short"), Numbers(Town.Short, GoodCount));
		if (Town.bOwnStock)
		{
			double Held[GoodCount];
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				Held[Good] = Town.Goods[Good].Stock;
			}
			Each->SetArrayField(TEXT("stock"), Numbers(Held, GoodCount));
		}
		TownList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("towns"), TownList);
	TArray<TSharedPtr<FJsonValue>> FieldList;
	for (const FSpaceField& Rocks : Drifts)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("place"), Rocks.Place);
		Each->SetArrayField(TEXT("reserve"), Numbers(Rocks.Reserve, GoodCount));
		Each->SetArrayField(TEXT("rich"), Numbers(Rocks.Rich, GoodCount));
		FieldList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("fields"), FieldList);
	TArray<TSharedPtr<FJsonValue>> FleetList;
	for (const FSpaceFleet& Fleet : Ships)
	{
		if (Fleet.State == FSpaceFleet::EState::Gone)
		{
			continue;
		}
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("id"), Fleet.Id);
		Each->SetNumberField(TEXT("kind"), static_cast<int32>(Fleet.Kind));
		Each->SetNumberField(TEXT("state"), static_cast<int32>(Fleet.State));
		Each->SetNumberField(TEXT("faction"), static_cast<int32>(Fleet.Faction));
		Each->SetStringField(TEXT("name"), Fleet.Name);
		Each->SetStringField(TEXT("captain"), Fleet.Captain);
		Each->SetNumberField(TEXT("lord"), Fleet.Lord);
		Each->SetNumberField(TEXT("ships"), Fleet.Ships);
		Each->SetNumberField(TEXT("strength"), Fleet.Strength);
		Each->SetNumberField(TEXT("hurt"), Fleet.Hurt);
		Each->SetNumberField(TEXT("home"), Fleet.Home);
		Each->SetNumberField(TEXT("at"), Fleet.At);
		Each->SetNumberField(TEXT("from"), Fleet.From);
		Each->SetNumberField(TEXT("to"), Fleet.To);
		Each->SetNumberField(TEXT("leg"), Fleet.Leg);
		Each->SetNumberField(TEXT("leg_seconds"), Fleet.LegSeconds);
		Each->SetNumberField(TEXT("wait"), Fleet.Wait);
		Each->SetNumberField(TEXT("capacity"), Fleet.Capacity);
		Each->SetNumberField(TEXT("purse"), Fleet.Purse);
		Each->SetNumberField(TEXT("plan"), static_cast<int32>(Fleet.Plan));
		Each->SetNumberField(TEXT("sold"), Fleet.Sold);
		Each->SetBoolField(TEXT("players"), Fleet.bPlayers);
		Each->SetNumberField(TEXT("goal"), Fleet.Goal);
		if (Fleet.bPlayers)
		{
			TArray<TSharedPtr<FJsonValue>> OnlyList;
			TArray<TSharedPtr<FJsonValue>> AvoidList;
			for (const int32 Place : Fleet.Only)
			{
				OnlyList.Add(MakeShared<FJsonValueNumber>(Place));
			}
			for (const int32 Place : Fleet.Avoid)
			{
				AvoidList.Add(MakeShared<FJsonValueNumber>(Place));
			}
			Each->SetArrayField(TEXT("only"), OnlyList);
			Each->SetArrayField(TEXT("avoid"), AvoidList);
		}
		Each->SetNumberField(TEXT("earned"), Fleet.Earned);
		double Cargo[GoodCount];
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			Cargo[Good] = Fleet.Cargo[Good];
		}
		Each->SetArrayField(TEXT("cargo"), Numbers(Cargo, GoodCount));
		FleetList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("fleets"), FleetList);
	TArray<TSharedPtr<FJsonValue>> LordList;
	for (const FSpaceLord& Who : Nobles)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("id"), Who.Id);
		Each->SetStringField(TEXT("name"), Who.Name);
		Each->SetNumberField(TEXT("faction"), static_cast<int32>(Who.Faction));
		Each->SetBoolField(TEXT("ruler"), Who.bRuler);
		Each->SetNumberField(TEXT("fleet"), Who.Fleet);
		Each->SetNumberField(TEXT("honour"), Who.Honour);
		Each->SetNumberField(TEXT("valour"), Who.Valour);
		Each->SetNumberField(TEXT("greed"), Who.Greed);
		Each->SetNumberField(TEXT("loyalty"), Who.Loyalty);
		Each->SetNumberField(TEXT("opinion"), Who.Opinion);
		Each->SetNumberField(TEXT("renown"), Who.Renown);
		Each->SetNumberField(TEXT("purse"), Who.Purse);
		Each->SetNumberField(TEXT("held_by"), static_cast<int32>(Who.HeldBy));
		Each->SetNumberField(TEXT("held_at"), Who.HeldAt);
		Each->SetNumberField(TEXT("free_at"), Who.FreeAt);
		Each->SetNumberField(TEXT("ransom"), Who.Ransom);
		Each->SetNumberField(TEXT("rest_until"), Who.RestUntil);
		Each->SetNumberField(TEXT("battles"), Who.Battles);
		Each->SetNumberField(TEXT("won"), Who.Won);
		Each->SetBoolField(TEXT("player"), Who.bPlayer);
		Each->SetNumberField(TEXT("favour"), static_cast<int32>(Who.Favour));
		Each->SetNumberField(TEXT("favour_place"), Who.FavourPlace);
		Each->SetNumberField(TEXT("favour_good"), static_cast<int32>(Who.FavourGood));
		Each->SetNumberField(TEXT("favour_amount"), Who.FavourAmount);
		Each->SetNumberField(TEXT("favour_until"), Who.FavourUntil);
		Each->SetNumberField(TEXT("gifts"), Who.Gifts);
		Each->SetNumberField(TEXT("audience"), Who.LastAudience);
		Each->SetNumberField(TEXT("spouse"), Who.Spouse);
		Each->SetNumberField(TEXT("courted_at"), Who.LastCourted);
		LordList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("lords"), LordList);
	TArray<TSharedPtr<FJsonValue>> RealmList;
	for (const FSpaceRealm& Realm : Realms)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("ruler"), Realm.Ruler);
		Each->SetNumberField(TEXT("treasury"), Realm.Treasury);
		Each->SetNumberField(TEXT("capital"), Realm.Capital);
		Each->SetNumberField(TEXT("target"), Realm.Target);
		Each->SetNumberField(TEXT("foe"), static_cast<int32>(Realm.Foe));
		Each->SetNumberField(TEXT("weariness"), Realm.Weariness);
		Each->SetNumberField(TEXT("reserve"), Realm.Reserve);
		Each->SetNumberField(TEXT("haulers"), Realm.Haulers);
		Each->SetNumberField(TEXT("kind"), static_cast<int32>(Realm.Kind));
		Each->SetNumberField(TEXT("liege"), static_cast<int32>(Realm.Liege));
		Each->SetNumberField(TEXT("spymaster"), Realm.Spymaster);
		Each->SetArrayField(TEXT("grievance"), Numbers(Realm.Grievance, FactionCount));
		RealmList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("realms"), RealmList);
	TArray<TSharedPtr<FJsonValue>> LaneList;
	for (const TPair<int32, double>& Lane : Lanes)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("key"), Lane.Key);
		Each->SetNumberField(TEXT("blood"), Lane.Value);
		LaneList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("lanes"), LaneList);
	TArray<TSharedPtr<FJsonValue>> OrderList;
	for (const FSpaceOrder& Order : Book)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetNumberField(TEXT("id"), Order.Id);
		Each->SetNumberField(TEXT("class"), static_cast<int32>(Order.Class));
		Each->SetNumberField(TEXT("buyer"), static_cast<int32>(Order.Buyer));
		Each->SetNumberField(TEXT("yard"), Order.Yard);
		Each->SetArrayField(TEXT("need"), Numbers(Order.Need, GoodCount));
		Each->SetNumberField(TEXT("hours"), Order.Hours);
		Each->SetNumberField(TEXT("price"), Order.Price);
		Each->SetNumberField(TEXT("placed"), Order.Placed);
		Each->SetStringField(TEXT("name"), Order.Name);
		Each->SetNumberField(TEXT("fleet"), Order.Fleet);
		Each->SetBoolField(TEXT("players"), Order.bPlayers);
		Each->SetNumberField(TEXT("home"), Order.Home);
		OrderList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("orders"), OrderList);
	Out->SetNumberField(TEXT("next_order"), NextOrder);
	Out->SetNumberField(TEXT("delivered"), Delivered);
	Out->SetNumberField(TEXT("renown"), Renown);
	TArray<TSharedPtr<FJsonValue>> StarList;
	for (const FSpaceStar& Star : Galaxy)
	{
		const TSharedRef<FJsonObject> Each = MakeShared<FJsonObject>();
		Each->SetArrayField(TEXT("sway"), Numbers(Star.Sway, FactionCount));
		Each->SetNumberField(TEXT("state"), static_cast<int32>(Star.State));
		Each->SetNumberField(TEXT("since"), Star.StateSince);
		StarList.Add(MakeShared<FJsonValueObject>(Each));
	}
	Out->SetArrayField(TEXT("stars"), StarList);
	Out->SetObjectField(TEXT("underground"), SaveUnderground());
	Out->SetObjectField(TEXT("houses"), SaveHouses());
	Out->SetObjectField(TEXT("company"), SaveCompany());
	return Out;
}

void FSpaceWorld::Load(const TSharedPtr<FJsonObject>& From, FSpaceFactions* Factions)
{
	if (!From.IsValid() || !bBuilt)
	{
		return; // (an old save, from before the world ran: the world as built stands)
	}
	ResetNewsDedup(this);
	const auto Read = [](const TSharedPtr<FJsonObject>& Each, const TCHAR* Field, double* Into, const int32 Count)
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Each->TryGetArrayField(Field, List))
		{
			for (int32 Index = 0; Index < Count && Index < List->Num(); ++Index)
			{
				Into[Index] = (*List)[Index]->AsNumber();
			}
		}
	};
	const auto Number = [](const TSharedPtr<FJsonObject>& Each, const TCHAR* Field, const double Default = 0.0)
	{
		double Value = Default;
		Each->TryGetNumberField(Field, Value);
		return Value;
	};
	Clock = Number(From, TEXT("clock"), Clock);
	DayDone = static_cast<int32>(Number(From, TEXT("day"), DayDone));
	NextFleet = static_cast<int32>(Number(From, TEXT("next_fleet"), NextFleet));
	NextLord = static_cast<int32>(Number(From, TEXT("next_lord"), NextLord));
	Dice = static_cast<uint32>(Number(From, TEXT("dice"), Dice)) | 1u;
	// The player's company first: the outposts it founded are places the rest is read into.
	const TSharedPtr<FJsonObject>* Company = nullptr;
	if (From->TryGetObjectField(TEXT("company"), Company))
	{
		LoadCompany(*Company, Factions);
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (From->TryGetArrayField(TEXT("towns"), List))
	{
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			FSpaceSettlement* Town = Each.IsValid() ? TownAt(static_cast<int32>(Number(Each, TEXT("place"), -1))) : nullptr;
			if (!Town)
			{
				continue;
			}
			Town->Population = Number(Each, TEXT("people"), Town->Population);
			Town->Prosperity = Number(Each, TEXT("prosperity"), Town->Prosperity);
			Town->Garrison = Number(Each, TEXT("garrison"), Town->Garrison);
			Town->GarrisonMax = Number(Each, TEXT("garrison_max"), Town->GarrisonMax);
			Town->Lord = static_cast<int32>(Number(Each, TEXT("lord"), Town->Lord));
			Town->SickUntil = Number(Each, TEXT("sick_until"));
			Town->PlentyUntil = Number(Each, TEXT("plenty_until"));
			Each->TryGetStringField(TEXT("sickness"), Town->Sickness);
			Each->TryGetBoolField(TEXT("capital"), Town->bCapital);
			Town->Tax = static_cast<int32>(Number(Each, TEXT("tax"), 1));
			Read(Each, TEXT("works"), Town->Works, WorksCount);
			Read(Each, TEXT("short"), Town->Short, GoodCount);
			if (Town->bOwnStock)
			{
				double Held[GoodCount] = {};
				for (int32 Good = 0; Good < GoodCount; ++Good)
				{
					Held[Good] = Town->Goods[Good].Stock;
				}
				Read(Each, TEXT("stock"), Held, GoodCount);
				for (int32 Good = 0; Good < GoodCount; ++Good)
				{
					Town->Goods[Good].Stock = Held[Good];
				}
			}
		}
	}
	if (From->TryGetArrayField(TEXT("fields"), List))
	{
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			FSpaceField* Rocks = Each.IsValid() ? Drift(static_cast<int32>(Number(Each, TEXT("place"), -1))) : nullptr;
			if (Rocks)
			{
				Read(Each, TEXT("reserve"), Rocks->Reserve, GoodCount);
				Read(Each, TEXT("rich"), Rocks->Rich, GoodCount);
			}
		}
	}
	if (From->TryGetArrayField(TEXT("fleets"), List))
	{
		Ships.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			if (!Each.IsValid())
			{
				continue;
			}
			FSpaceFleet Fleet;
			Fleet.Id = static_cast<int32>(Number(Each, TEXT("id")));
			Fleet.Kind = static_cast<FSpaceFleet::EKind>(static_cast<int32>(Number(Each, TEXT("kind"))));
			Fleet.State = static_cast<FSpaceFleet::EState>(static_cast<int32>(Number(Each, TEXT("state"))));
			Fleet.Faction = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("faction"))));
			Each->TryGetStringField(TEXT("name"), Fleet.Name);
			Each->TryGetStringField(TEXT("captain"), Fleet.Captain);
			Fleet.Lord = static_cast<int32>(Number(Each, TEXT("lord"), -1));
			Fleet.Ships = static_cast<int32>(Number(Each, TEXT("ships"), 2));
			Fleet.Strength = Number(Each, TEXT("strength"), 2.0);
			Fleet.Hurt = Number(Each, TEXT("hurt"));
			Fleet.Home = static_cast<int32>(Number(Each, TEXT("home"), -1));
			Fleet.At = static_cast<int32>(Number(Each, TEXT("at"), -1));
			Fleet.From = static_cast<int32>(Number(Each, TEXT("from"), -1));
			Fleet.To = static_cast<int32>(Number(Each, TEXT("to"), -1));
			Fleet.Leg = Number(Each, TEXT("leg"));
			Fleet.LegSeconds = Number(Each, TEXT("leg_seconds"), 100.0);
			Fleet.Wait = Number(Each, TEXT("wait"));
			Fleet.Capacity = static_cast<int32>(Number(Each, TEXT("capacity"), 40));
			Fleet.Purse = static_cast<int32>(Number(Each, TEXT("purse")));
			Fleet.Plan = static_cast<ESpaceGood>(static_cast<int32>(Number(Each, TEXT("plan"), GoodCount)));
			Fleet.Sold = static_cast<int32>(Number(Each, TEXT("sold")));
			Each->TryGetBoolField(TEXT("players"), Fleet.bPlayers);
			Fleet.Goal = static_cast<int32>(Number(Each, TEXT("goal"), -1));
			const TArray<TSharedPtr<FJsonValue>>* Orders = nullptr;
			if (Each->TryGetArrayField(TEXT("only"), Orders))
			{
				for (const TSharedPtr<FJsonValue>& Place : *Orders)
				{
					Fleet.Only.Add(static_cast<int32>(Place->AsNumber()));
				}
			}
			if (Each->TryGetArrayField(TEXT("avoid"), Orders))
			{
				for (const TSharedPtr<FJsonValue>& Place : *Orders)
				{
					Fleet.Avoid.Add(static_cast<int32>(Place->AsNumber()));
				}
			}
			Fleet.Earned = static_cast<int32>(Number(Each, TEXT("earned")));
			double Cargo[GoodCount] = {};
			Read(Each, TEXT("cargo"), Cargo, GoodCount);
			for (int32 Good = 0; Good < GoodCount; ++Good)
			{
				Fleet.Cargo[Good] = static_cast<int32>(Cargo[Good]);
			}
			Ships.Add(Fleet);
		}
	}
	if (From->TryGetArrayField(TEXT("lords"), List))
	{
		Nobles.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			if (!Each.IsValid())
			{
				continue;
			}
			FSpaceLord Who;
			Who.Id = static_cast<int32>(Number(Each, TEXT("id")));
			Each->TryGetStringField(TEXT("name"), Who.Name);
			Who.Faction = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("faction"))));
			Each->TryGetBoolField(TEXT("ruler"), Who.bRuler);
			Who.Fleet = static_cast<int32>(Number(Each, TEXT("fleet"), -1));
			Who.Honour = static_cast<int32>(Number(Each, TEXT("honour")));
			Who.Valour = static_cast<int32>(Number(Each, TEXT("valour"), 50));
			Who.Greed = static_cast<int32>(Number(Each, TEXT("greed"), 50));
			Who.Loyalty = Number(Each, TEXT("loyalty"), 40.0);
			Who.Opinion = Number(Each, TEXT("opinion"));
			Who.Renown = static_cast<int32>(Number(Each, TEXT("renown"), 100));
			Who.Purse = static_cast<int32>(Number(Each, TEXT("purse")));
			Who.HeldBy = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("held_by"), 255)));
			Who.HeldAt = static_cast<int32>(Number(Each, TEXT("held_at"), -1));
			Who.FreeAt = Number(Each, TEXT("free_at"));
			Who.Ransom = static_cast<int32>(Number(Each, TEXT("ransom")));
			Who.RestUntil = Number(Each, TEXT("rest_until"));
			Who.Battles = static_cast<int32>(Number(Each, TEXT("battles")));
			Who.Won = static_cast<int32>(Number(Each, TEXT("won")));
			Each->TryGetBoolField(TEXT("player"), Who.bPlayer);
			Who.Favour = static_cast<FSpaceLord::EFavour>(static_cast<int32>(Number(Each, TEXT("favour"))));
			Who.FavourPlace = static_cast<int32>(Number(Each, TEXT("favour_place"), -1));
			Who.FavourGood = static_cast<ESpaceGood>(static_cast<int32>(Number(Each, TEXT("favour_good"))));
			Who.FavourAmount = static_cast<int32>(Number(Each, TEXT("favour_amount")));
			Who.FavourUntil = Number(Each, TEXT("favour_until"));
			Who.Gifts = static_cast<int32>(Number(Each, TEXT("gifts")));
			Who.LastAudience = Number(Each, TEXT("audience"));
			Who.Spouse = static_cast<int32>(Number(Each, TEXT("spouse"), -1));
			Who.LastCourted = Number(Each, TEXT("courted_at"));
			if (Who.bPlayer)
			{
				PlayerId = Who.Id;
			}
			Nobles.Add(Who);
		}
	}
	if (From->TryGetArrayField(TEXT("realms"), List))
	{
		for (int32 Index = 0; Index < List->Num() && Index < FactionCount; ++Index)
		{
			const TSharedPtr<FJsonObject> Each = (*List)[Index]->AsObject();
			if (!Each.IsValid())
			{
				continue;
			}
			FSpaceRealm& Realm = Realms[Index];
			Realm.Ruler = static_cast<int32>(Number(Each, TEXT("ruler"), Realm.Ruler));
			Realm.Treasury = static_cast<int32>(Number(Each, TEXT("treasury"), Realm.Treasury));
			Realm.Capital = static_cast<int32>(Number(Each, TEXT("capital"), Realm.Capital));
			Realm.Target = static_cast<int32>(Number(Each, TEXT("target"), -1));
			Realm.Foe = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("foe"), 255)));
			Realm.Weariness = Number(Each, TEXT("weariness"));
			Realm.Reserve = Number(Each, TEXT("reserve"), Realm.Reserve);
			Realm.Haulers = static_cast<int32>(Number(Each, TEXT("haulers"), Realm.Haulers));
			Realm.Kind = static_cast<ESpacePolity>(static_cast<int32>(Number(Each, TEXT("kind"), static_cast<int32>(Realm.Kind))));
			Realm.Liege = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("liege"), static_cast<int32>(Realm.Liege))));
			Realm.Spymaster = static_cast<int32>(Number(Each, TEXT("spymaster"), -1));
			Realm.Faction = static_cast<ESpaceFaction>(Index);
			Read(Each, TEXT("grievance"), Realm.Grievance, FactionCount);
		}
	}
	if (From->TryGetArrayField(TEXT("lanes"), List))
	{
		Lanes.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			if (Each.IsValid())
			{
				Lanes.Add(static_cast<int32>(Number(Each, TEXT("key"))), Number(Each, TEXT("blood")));
			}
		}
	}
	if (From->TryGetArrayField(TEXT("orders"), List))
	{
		Book.Reset();
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Each = Value->AsObject();
			if (!Each.IsValid())
			{
				continue;
			}
			FSpaceOrder Order;
			Order.Id = static_cast<int32>(Number(Each, TEXT("id")));
			Order.Class = static_cast<FSpaceOrder::EClass>(static_cast<int32>(Number(Each, TEXT("class"))));
			Order.Buyer = static_cast<ESpaceFaction>(static_cast<int32>(Number(Each, TEXT("buyer"), 255)));
			Order.Yard = static_cast<int32>(Number(Each, TEXT("yard"), -1));
			Read(Each, TEXT("need"), Order.Need, GoodCount);
			Order.Hours = Number(Each, TEXT("hours"));
			Order.Price = static_cast<int32>(Number(Each, TEXT("price")));
			Order.Placed = Number(Each, TEXT("placed"));
			Each->TryGetStringField(TEXT("name"), Order.Name);
			Order.Fleet = static_cast<uint8>(Number(Each, TEXT("fleet")));
			Each->TryGetBoolField(TEXT("players"), Order.bPlayers);
			Order.Home = static_cast<int32>(Number(Each, TEXT("home"), -1));
			Book.Add(Order);
		}
	}
	NextOrder = static_cast<int32>(Number(From, TEXT("next_order"), NextOrder));
	Delivered = static_cast<int32>(Number(From, TEXT("delivered"), Delivered));
	Renown = static_cast<int32>(Number(From, TEXT("renown"), Renown));
	if (From->TryGetArrayField(TEXT("stars"), List))
	{
		for (int32 Index = 0; Index < List->Num() && Index < Galaxy.Num(); ++Index)
		{
			const TSharedPtr<FJsonObject> Each = (*List)[Index]->AsObject();
			if (Each.IsValid())
			{
				Read(Each, TEXT("sway"), Galaxy[Index].Sway, FactionCount);
				Galaxy[Index].State = static_cast<ESpaceSystemState>(static_cast<int32>(Number(Each, TEXT("state"))));
				Galaxy[Index].StateSince = Number(Each, TEXT("since"));
			}
		}
	}
	const TSharedPtr<FJsonObject>* Under = nullptr;
	if (From->TryGetObjectField(TEXT("underground"), Under))
	{
		LoadUnderground(*Under);
	}
	const TSharedPtr<FJsonObject>* Houses = nullptr;
	LoadHouses(From->TryGetObjectField(TEXT("houses"), Houses) ? *Houses : nullptr);
	// What is on its way somewhere is promised there.
	Promised.Reset();
	for (const FSpaceFleet& Fleet : Ships)
	{
		if (Fleet.Kind == FSpaceFleet::EKind::Hauler && Fleet.Moving() && Fleet.Plan < ESpaceGood::Count)
		{
			Promised.FindOrAdd(Fleet.To * 32 + I(Fleet.Plan)) += Fleet.Cargo[I(Fleet.Plan)];
		}
	}
}

// --- the galaxy beyond Helion ----------------------------------------------------------------------------
//
// A small galaxy to begin with, made by hand so that it is the same every game: ten systems in three sectors. The
// Core is the Commonwealth's own; the March, where Helion lies, is member worlds, mines and a shipyard; the Verge is
// the frontier, with pirates' holes and a free state that owes the Commonwealth nothing. More systems and sectors are
// more lines here, not a different world.

void FSpaceWorld::MakeStars(const FSpaceSystem& System)
{
	Regions = {{TEXT("the Core"), true, false}, {TEXT("the Helion March"), false, false}, {TEXT("the Verge"), false, true}};
	struct FStarPlan
	{
		const TCHAR* Name;
		int32 Sector;
		double X;
		double Y;
	};
	const FStarPlan Plan[] = {
		{TEXT("Aurum"), 0, 0.0, 0.0}, {TEXT("Castor"), 0, 6.0, 4.0}, {TEXT("Vesta"), 0, 5.0, -5.0},
		{TEXT("Kessing"), 1, 16.0, -2.0}, {TEXT("Helion"), 1, 22.0, 4.0}, {TEXT("Tamber"), 1, 24.0, -6.0}, {TEXT("Orrin"), 1, 18.0, 10.0},
		{TEXT("Sable"), 2, 32.0, 8.0}, {TEXT("Drift"), 2, 33.0, -4.0}, {TEXT("Tarsis"), 2, 40.0, 2.0},
	};
	const int32 Links[][2] = {{0, 1}, {0, 2}, {1, 2}, {2, 3}, {1, 6}, {3, 4}, {3, 5}, {4, 6}, {4, 5}, {5, 8}, {6, 7}, {7, 8}, {8, 9}, {7, 9}};
	Galaxy.Reset();
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Plan); ++Index)
	{
		FSpaceStar Star;
		Star.Id = Index;
		Star.Name = Plan[Index].Name;
		Star.Sector = Plan[Index].Sector;
		Star.X = Plan[Index].X;
		Star.Y = Plan[Index].Y;
		Star.bHome = Star.Name == TEXT("Helion");
		Galaxy.Add(Star);
	}
	for (const auto& Link : Links)
	{
		Galaxy[Link[0]].Lanes.AddUnique(Link[1]);
		Galaxy[Link[1]].Lanes.AddUnique(Link[0]);
	}
	Home = Galaxy.IndexOfByPredicate([](const FSpaceStar& Each) { return Each.bHome; });
	// How many jumps from each system to each other, by the lanes.
	const int32 Count = Galaxy.Num();
	JumpTable.Init(99, Count * Count);
	for (int32 From = 0; From < Count; ++From)
	{
		TArray<int32> Queue = {From};
		JumpTable[From * Count + From] = 0;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 At = Queue[Head];
			for (const int32 Next : Galaxy[At].Lanes)
			{
				if (JumpTable[From * Count + Next] == 99)
				{
					JumpTable[From * Count + Next] = JumpTable[From * Count + At] + 1;
					Queue.Add(Next);
				}
			}
		}
	}
	// Helion's jump point: well out from Arden, on the far side from the sun.
	JumpPointM = planet::normalized(System.Place(FSpaceSystem::Sun).CentreM) * -4.0e8;
}

FSpaceSettlement& FSpaceWorld::AddTown(const int32 Star, const ESpaceTownKind Kind, const FString& Name, const ESpaceFaction Owner, FSpaceFactions& Factions)
{
	struct FKindPlan
	{
		double Population;
		double Garrison;
		TArray<TPair<ESpaceWorks, double>> Works;
	};
	static const TMap<ESpaceTownKind, FKindPlan> Plans = {
		{ESpaceTownKind::Capital, {120.0, 70.0, {{ESpaceWorks::Farm, 16.0}, {ESpaceWorks::Wells, 4.0}, {ESpaceWorks::Clinic, 5.0}, {ESpaceWorks::Fab, 4.0}, {ESpaceWorks::Workshop, 4.0},
			{ESpaceWorks::Atelier, 3.0}}}},
		{ESpaceTownKind::Industry, {60.0, 40.0, {{ESpaceWorks::Smelter, 18.0}, {ESpaceWorks::Workshop, 8.0}, {ESpaceWorks::Fab, 6.0}, {ESpaceWorks::Foundry, 8.0},
			{ESpaceWorks::Armoury, 3.0}, {ESpaceWorks::DriveWorks, 2.0}, {ESpaceWorks::Farm, 5.0}, {ESpaceWorks::Wells, 3.0}, {ESpaceWorks::GasPlant, 3.0}}}},
		{ESpaceTownKind::Farming, {40.0, 20.0, {{ESpaceWorks::Farm, 32.0}, {ESpaceWorks::Wells, 10.0}, {ESpaceWorks::Clinic, 1.0}}}},
		{ESpaceTownKind::Mining, {12.0, 10.0, {{ESpaceWorks::OreDig, 14.0}, {ESpaceWorks::LumeniteDig, 3.0}, {ESpaceWorks::IceCutter, 6.0}, {ESpaceWorks::Farm, 1.5}}}},
		{ESpaceTownKind::GasWorks, {10.0, 10.0, {{ESpaceWorks::GasPlant, 16.0}, {ESpaceWorks::IceCutter, 3.0}}}},
		{ESpaceTownKind::Yard, {18.0, 25.0, {{ESpaceWorks::Foundry, 5.0}, {ESpaceWorks::DriveWorks, 3.0}, {ESpaceWorks::Armoury, 3.0}, {ESpaceWorks::Smelter, 4.0},
			{ESpaceWorks::Farm, 2.0}, {ESpaceWorks::Wells, 1.5}}}},
		{ESpaceTownKind::Trade, {8.0, 15.0, {{ESpaceWorks::Wells, 2.0}}}},
		{ESpaceTownKind::Haven, {3.0, 12.0, {{ESpaceWorks::Farm, 0.5}, {ESpaceWorks::Wells, 0.5}}}},
		{ESpaceTownKind::Outpost, {4.0, 6.0, {{ESpaceWorks::Wells, 3.0}, {ESpaceWorks::Farm, 4.0}}}},
	};
	const FKindPlan& Plan = Plans.FindChecked(Kind);
	FSpaceSettlement Town;
	Town.Place = NextPlace++;
	Town.Star = Star;
	Town.Kind = Kind;
	Town.bOwnStock = true;
	Town.Population = Plan.Population * (0.85 + 0.3 * Chance());
	Town.Prosperity = 55.0 + (Roll() % 25);
	Town.Garrison = Town.GarrisonMax = Plan.Garrison;
	for (const TPair<ESpaceWorks, double>& Each : Plan.Works)
	{
		Town.Works[I(Each.Key)] = Each.Value;
	}
	// What its warehouses are kept at: about sixteen hours of what goes through them, of everything (a place of the galaxy
	// trades in all goods; it simply asks little for what it makes and much for what it lacks).
	double Through[GoodCount] = {};
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		Through[Good] = Town.Population * Need[Good];
	}
	for (int32 Works = 0; Works < WorksCount; ++Works)
	{
		const double Level = Town.Works[Works];
		Through[I(Infos[Works].Out)] += Level;
		for (int32 Input = 0; Input < 3; ++Input)
		{
			if (Infos[Works].In[Input] < ESpaceGood::Count)
			{
				Through[I(Infos[Works].In[Input])] += Level * Infos[Works].PerTonne[Input];
			}
		}
	}
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		FSpaceStock& Stock = Town.Goods[Good];
		Stock.Target = 8.0 + 16.0 * Through[Good];
		Stock.Stock = Stock.Target * (0.6 + 0.5 * Chance());
	}
	Factions.SetOwner(Town.Place, Owner);
	PlaceNames.Add(Town.Place, Name);
	Towns.Add(Town);
	return Towns.Last();
}

FSpaceField& FSpaceWorld::AddField(const int32 Star, const FString& Name, const double Water, const double Ore, const double Lumenite)
{
	FSpaceField Rocks;
	Rocks.Place = NextPlace++;
	Rocks.Star = Star;
	Rocks.Rich[I(ESpaceGood::Water)] = Water;
	Rocks.Rich[I(ESpaceGood::Ferrite)] = Ore;
	Rocks.Rich[I(ESpaceGood::Lumenite)] = Lumenite;
	for (int32 Good = 0; Good < GoodCount; ++Good)
	{
		Rocks.Reserve[Good] = Rocks.Rich[Good] * (0.8 + 0.2 * Chance());
	}
	PlaceNames.Add(Rocks.Place, Name);
	Drifts.Add(Rocks);
	return Drifts.Last();
}

void FSpaceWorld::AddLords(const ESpaceFaction Faction, const int32 Count)
{
	FSpaceRealm& Realm = RealmOf(Faction);
	const int32 Index = I(Faction);
	const int32 Kind = static_cast<int32>(Realm.Kind);
	for (int32 Each = 0; Each < Count; ++Each)
	{
		FSpaceLord Lord;
		Lord.Id = NextLord++;
		Lord.Faction = Faction;
		Lord.bRuler = Each == 0;
		const TCHAR* Title = Index < 5 ? (Lord.bRuler ? LocalRuler[Index] : LocalLord[Index]) : (Lord.bRuler ? KindRuler[Kind] : KindLord[Kind]);
		Lord.Name = FString::Printf(TEXT("%s %s %s"), Title, Given[Roll() % UE_ARRAY_COUNT(Given)], Family[Roll() % UE_ARRAY_COUNT(Family)]);
		Lord.Honour = static_cast<int32>(Roll() % 81) - 40;
		Lord.Valour = 25 + static_cast<int32>(Roll() % 70);
		Lord.Greed = 15 + static_cast<int32>(Roll() % 80);
		Lord.Loyalty = Lord.bRuler ? 100.0 : 20.0 + (Roll() % 50);
		Lord.Renown = Lord.bRuler ? 320 : 90 + static_cast<int32>(Roll() % 160);
		Lord.Purse = 1500 + static_cast<int32>(Roll() % 2500);
		if (Realm.Kind == ESpacePolity::Pirates)
		{
			Lord.Honour = FMath::Min(Lord.Honour, -10);
			Lord.Valour = FMath::Max(Lord.Valour, 55);
		}
		if (Lord.bRuler)
		{
			Realm.Ruler = Lord.Id;
		}
		Nobles.Add(Lord);
	}
}

void FSpaceWorld::MakeGalaxy(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	const auto StarNamed = [this](const TCHAR* Name) { return Galaxy.IndexOfByPredicate([Name](const FSpaceStar& Each) { return Each.Name == Name; }); };
	// The powers of the galaxy beyond Helion.
	struct FPower
	{
		ESpaceFaction Slot;
		ESpacePolity Kind;
		const TCHAR* Name;
		const TCHAR* Short;
		const TCHAR* What;
		FLinearColor Colour;
		const TCHAR* Emblem;
		const TCHAR* Leader;
		int32 Treasury;
		int32 Lords;
		int32 Haulers, Miners, Patrols, Raiders;
	};
	const auto Slot = [](const int32 N) { return static_cast<ESpaceFaction>(static_cast<int32>(ESpaceFaction::FirstGenerated) + N); };
	const ESpaceFaction Kessing = Slot(0), Vesta = Slot(1), Halvard = Slot(2), Okonjo = Slot(3), Deepvein = Slot(4), Spinward = Slot(5), Tarsis = Slot(6),
		Sable = Slot(7), Jackals = Slot(8);
	const FPower Powers[] = {
		{ESpaceFaction::Commonwealth, ESpacePolity::Government, TEXT(""), TEXT(""), TEXT(""), FLinearColor::White, TEXT(""), TEXT(""), 60000, 5, 3, 0, 3, 0},
		{Kessing, ESpacePolity::Member, TEXT("Kessing Assembly"), TEXT("Kessing"), TEXT("The elected government of Kessing, a member world of the Commonwealth."),
			FLinearColor(0.55f, 0.75f, 0.95f), TEXT("star"), TEXT("President"), 15000, 2, 2, 0, 1, 0},
		{Vesta, ESpacePolity::Member, TEXT("Vesta Agrarian Union"), TEXT("Vesta"), TEXT("The farmers' government of Vesta, whose fields feed the Core."),
			FLinearColor(0.6f, 0.9f, 0.45f), TEXT("leaf"), TEXT("President"), 12000, 2, 2, 0, 1, 0},
		{Halvard, ESpacePolity::Corporation, TEXT("Halvard Yards"), TEXT("Halvard"), TEXT("Shipbuilders of Castor: haulers, frigates and the Commonwealth's capital ships."),
			FLinearColor(0.75f, 0.75f, 0.8f), TEXT("hex"), TEXT("Chief Executive"), 30000, 1, 2, 0, 0, 0},
		{Okonjo, ESpacePolity::Corporation, TEXT("Okonjo Drive Works"), TEXT("Okonjo"), TEXT("Shipbuilders of Orrin, known for their drives; they sell to anyone who pays."),
			FLinearColor(0.95f, 0.6f, 0.3f), TEXT("hex"), TEXT("Chief Executive"), 22000, 1, 2, 0, 0, 0},
		{Deepvein, ESpacePolity::Corporation, TEXT("Deepvein Consolidated"), TEXT("Deepvein"), TEXT("Miners of the March and the Verge: ore, ice and lumenite by the shipload."),
			FLinearColor(0.7f, 0.55f, 0.4f), TEXT("ring"), TEXT("Chief Executive"), 18000, 1, 2, 3, 0, 0},
		{Spinward, ESpacePolity::Guild, TEXT("Spinward Haulers' Guild"), TEXT("Spinward"), TEXT("The haulers' guild of the Core and the March: they carry what the corporations make."),
			FLinearColor(0.5f, 0.85f, 0.85f), TEXT("ring"), TEXT("Guildmaster"), 9000, 1, 4, 0, 0, 0},
		{Tarsis, ESpacePolity::State, TEXT("Tarsis Free State"), TEXT("Tarsis"), TEXT("A free world of the Verge that owes the Commonwealth nothing, and means to keep it so."),
			FLinearColor(0.85f, 0.4f, 0.75f), TEXT("star"), TEXT("Consul"), 14000, 3, 3, 0, 2, 0},
		{Sable, ESpacePolity::Pirates, TEXT("Sable Reavers"), TEXT("Reavers"), TEXT("Pirates of Sable: they take what the Verge's lanes carry."),
			FLinearColor(0.85f, 0.2f, 0.3f), TEXT("kite"), TEXT("Warlord"), 4000, 2, 0, 0, 0, 2},
		{Jackals, ESpacePolity::Pirates, TEXT("Drift Jackals"), TEXT("Jackals"), TEXT("A pirate band of the Drift: small, quick, and hungry."),
			FLinearColor(0.9f, 0.45f, 0.2f), TEXT("kite"), TEXT("Warlord"), 3000, 1, 0, 0, 0, 2},
	};
	for (const FPower& Power : Powers)
	{
		if (Power.Slot != ESpaceFaction::Commonwealth)
		{
			FSpaceFactions::Register(Power.Slot, Power.Name, Power.Short, Power.What, Power.Colour, Power.Emblem, Power.Leader);
		}
		FSpaceRealm& Realm = RealmOf(Power.Slot);
		Realm.Kind = Power.Kind;
		Realm.Treasury = Power.Treasury;
		Realm.Haulers = Power.Haulers;
		Realm.Miners = Power.Miners;
		Realm.Patrols = Power.Patrols;
		Realm.Raiders = Power.Raiders;
		Realm.Liege = Power.Kind == ESpacePolity::Member ? ESpaceFaction::Commonwealth : ESpaceFaction::None;
		AddLords(Power.Slot, Power.Lords);
	}
	// Their places.
	const ESpaceFaction Commonwealth = ESpaceFaction::Commonwealth;
	struct FPlacePlan
	{
		const TCHAR* Star;
		ESpaceTownKind Kind;
		const TCHAR* Name;
		ESpaceFaction Owner;
		bool bSeat;
	};
	const FPlacePlan Places[] = {
		{TEXT("Aurum"), ESpaceTownKind::Capital, TEXT("AURUM PRIME"), Commonwealth, true},
		{TEXT("Aurum"), ESpaceTownKind::Trade, TEXT("AURUM HIGHDOCK"), Commonwealth, false},
		{TEXT("Castor"), ESpaceTownKind::Industry, TEXT("CASTOR FORGE"), Commonwealth, false},
		{TEXT("Castor"), ESpaceTownKind::Yard, TEXT("HALVARD YARDS"), Halvard, true},
		{TEXT("Vesta"), ESpaceTownKind::Farming, TEXT("VESTA"), Vesta, true},
		{TEXT("Vesta"), ESpaceTownKind::Trade, TEXT("VESTA EXCHANGE"), Spinward, true},
		{TEXT("Kessing"), ESpaceTownKind::Capital, TEXT("KESSING"), Kessing, true},
		{TEXT("Kessing"), ESpaceTownKind::Farming, TEXT("KESSING FIELDS"), Kessing, false},
		{TEXT("Tamber"), ESpaceTownKind::Mining, TEXT("TAMBER DEEP"), Deepvein, true},
		{TEXT("Orrin"), ESpaceTownKind::GasWorks, TEXT("ORRIN SKIMWORKS"), Commonwealth, false},
		{TEXT("Orrin"), ESpaceTownKind::Yard, TEXT("OKONJO YARDS"), Okonjo, true},
		{TEXT("Sable"), ESpaceTownKind::Haven, TEXT("SABLE HOLE"), Sable, true},
		{TEXT("Drift"), ESpaceTownKind::Mining, TEXT("DRIFT STATION"), Deepvein, false},
		{TEXT("Drift"), ESpaceTownKind::Haven, TEXT("JACKALS' REST"), Jackals, true},
		{TEXT("Tarsis"), ESpaceTownKind::Capital, TEXT("TARSIS"), Tarsis, true},
		{TEXT("Tarsis"), ESpaceTownKind::Farming, TEXT("TARSIS REACH"), Tarsis, false},
	};
	for (const FPlacePlan& Plan : Places)
	{
		FSpaceSettlement& Town = AddTown(StarNamed(Plan.Star), Plan.Kind, Plan.Name, Plan.Owner, Factions);
		if (Plan.bSeat)
		{
			RealmOf(Plan.Owner).Capital = Town.Place;
			Town.bCapital = true;
			Town.Lord = Realm(Plan.Owner).Ruler;
		}
	}
	AddField(StarNamed(TEXT("Tamber")), TEXT("THE TAMBER BELT"), 4000.0, 6000.0, 600.0);
	AddField(StarNamed(TEXT("Drift")), TEXT("THE LONG DRIFT"), 2000.0, 4000.0, 900.0);
	AddField(StarNamed(TEXT("Sable")), TEXT("SABLE WRECKFIELD"), 3000.0, 3000.0, 200.0);
	// Places that are not a seat go to their realm's lords without land, in turn.
	for (FSpaceSettlement& Town : Towns)
	{
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		if (Town.Lord >= 0 || Owner >= ESpaceFaction::Count)
		{
			continue;
		}
		for (const FSpaceLord& Lord : Nobles)
		{
			if (Lord.Faction == Owner && !Lord.bRuler && !Towns.ContainsByPredicate([&Lord](const FSpaceSettlement& Each) { return Each.Lord == Lord.Id; }))
			{
				Town.Lord = Lord.Id;
				break;
			}
		}
		Town.Lord = Town.Lord >= 0 ? Town.Lord : Realm(Owner).Ruler;
	}
	// How the powers stand with one another: the Commonwealth and its members close, the corporations and the guild on good
	// terms with anyone who pays, Tarsis cold toward the Commonwealth, and the pirates at war with all of them.
	TArray<ESpaceFaction> Lawful = {ESpaceFaction::Concord, ESpaceFaction::Combine, ESpaceFaction::Freeholders, ESpaceFaction::Guild, Commonwealth, Kessing, Vesta, Halvard,
		Okonjo, Deepvein, Spinward, Tarsis};
	for (const ESpaceFaction A : Lawful)
	{
		for (const ESpaceFaction B : Lawful)
		{
			if (I(A) < I(B) && (I(A) >= 5 || I(B) >= 5))
			{
				Factions.Sour(A, B, 15.0);
			}
		}
	}
	for (const ESpaceFaction Member : {ESpaceFaction::Concord, Kessing, Vesta})
	{
		Factions.Sour(Commonwealth, Member, 45.0);
	}
	Factions.Sour(Kessing, Vesta, 15.0);
	Factions.Sour(Tarsis, Commonwealth, -60.0);
	Factions.Sour(Tarsis, Kessing, -40.0);
	Factions.Sour(Tarsis, Vesta, -40.0);
	for (const ESpaceFaction Pirate : {Sable, Jackals})
	{
		for (const ESpaceFaction Other : Lawful)
		{
			Factions.DeclareWar(Pirate, Other, 0.0);
			Factions.Sour(Pirate, Other, -80.0);
		}
	}
	Factions.DeclareWar(Sable, Jackals, 0.0);
	// Their fleets, at their seats (miners at a mining colony, raiders at their holes).
	for (const FPower& Power : Powers)
	{
		const FSpaceRealm& Realm = this->Realm(Power.Slot);
		int32 MineAt = Realm.Capital;
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Town.Kind == ESpaceTownKind::Mining && Factions.Owner(Town.Place) == Power.Slot)
			{
				MineAt = Town.Place;
			}
		}
		const TPair<FSpaceFleet::EKind, int32> Kinds[] = {{FSpaceFleet::EKind::Hauler, Realm.Haulers}, {FSpaceFleet::EKind::Miner, Realm.Miners},
			{FSpaceFleet::EKind::Patrol, Realm.Patrols}, {FSpaceFleet::EKind::Raider, Realm.Raiders}};
		for (const TPair<FSpaceFleet::EKind, int32>& Kind : Kinds)
		{
			for (int32 Count = 0; Count < Kind.Value; ++Count)
			{
				FSpaceFleet& Made = NewFleet(Kind.Key, Power.Slot, Kind.Key == FSpaceFleet::EKind::Miner ? MineAt : Realm.Capital, 2);
				Made.Wait = (Roll() % 1000) / 1000.0 * Hour * 3.0;
			}
		}
	}
	// And free traders working the Core's exchanges.
	for (const TCHAR* Exchange : {TEXT("AURUM HIGHDOCK"), TEXT("VESTA EXCHANGE")})
	{
		for (const FSpaceSettlement& Town : Towns)
		{
			if (NameOf(Town.Place) == Exchange)
			{
				for (int32 Count = 0; Count < 3; ++Count)
				{
					NewFleet(FSpaceFleet::EKind::Hauler, ESpaceFaction::None, Town.Place, 2).Wait = (Roll() % 1000) / 1000.0 * Hour * 3.0;
				}
				break;
			}
		}
	}
	(void)System;
	(void)Economy;
}

// --- ships: ordered, built from components at the yards, handed over ------------------------------------------------

namespace
{
	struct FClassPlan
	{
		const TCHAR* Name;
		double Plating, Drives, Ordnance, Electronics;
		double Hours;
		int32 Price;
	};
	const FClassPlan ClassPlans[static_cast<int32>(FSpaceOrder::EClass::Count)] = {
		{TEXT("freighters"), 8.0, 3.0, 0.0, 1.5, 16.0, 4200},
		{TEXT("patrol craft"), 6.0, 3.0, 4.0, 2.0, 20.0, 5600},
		{TEXT("frigates"), 22.0, 7.0, 12.0, 5.0, 40.0, 16000},
		{TEXT("capital ship"), 120.0, 30.0, 60.0, 20.0, 240.0, 120000},
	};
	const TCHAR* CapitalNames[] = {TEXT("Indomitable"), TEXT("Sovereign"), TEXT("Resolute"), TEXT("Vigilant"), TEXT("Steadfast"), TEXT("Dauntless"), TEXT("Majesty"),
		TEXT("Bulwark")};
}

const TCHAR* FSpaceWorld::ClassName(const FSpaceOrder::EClass Class)
{
	return ClassPlans[FMath::Clamp(static_cast<int32>(Class), 0, static_cast<int32>(FSpaceOrder::EClass::Count) - 1)].Name;
}

int32 FSpaceWorld::Reach(const FSpaceFleet& Each) const
{
	if (Each.bPlayers)
	{
		return 1;
	}
	if (StarOf(Each.Home) != Home)
	{
		return 2;
	}
	return Each.Faction == ESpaceFaction::None ? 1 : 0;
}

bool FSpaceWorld::Order(const ESpaceFaction Buyer, const FSpaceOrder::EClass Class, FSpaceFactions& Factions, const FSpaceFleet::EKind Makes)
{
	// Where: the nearest yard whose owners will build for the buyer (not at war with them), the least busy if two are near.
	int32 Best = -1;
	double BestScore = 1.0e9;
	const int32 Seat = Realm(Buyer).Capital;
	for (const FSpaceSettlement& Town : Towns)
	{
		if (Town.Kind != ESpaceTownKind::Yard || Foes(Factions, Factions.Owner(Town.Place), Buyer) || UnderSiege(Town.Place))
		{
			continue;
		}
		int32 Busy = 0;
		for (const FSpaceOrder& Each : Book)
		{
			Busy += Each.Yard == Town.Place ? 1 : 0;
		}
		const double Score = Jumps(StarOf(Seat), Town.Star) + Busy * 0.6;
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Town.Place;
		}
	}
	const FClassPlan& Plan = ClassPlans[static_cast<int32>(Class)];
	FSpaceRealm& Payer = RealmOf(Buyer);
	if (Best < 0 || Payer.Treasury < Plan.Price)
	{
		return false;
	}
	Payer.Treasury -= Plan.Price; // (paid up front; the yard's owners have it when the ships are handed over)
	FSpaceOrder Made;
	Made.Id = NextOrder++;
	Made.Class = Class;
	Made.Buyer = Buyer;
	Made.Yard = Best;
	Made.Need[I(ESpaceGood::Plating)] = Plan.Plating;
	Made.Need[I(ESpaceGood::Drives)] = Plan.Drives;
	Made.Need[I(ESpaceGood::Ordnance)] = Plan.Ordnance;
	Made.Need[I(ESpaceGood::Electronics)] = Plan.Electronics;
	Made.Hours = Plan.Hours;
	Made.Price = Plan.Price;
	Made.Placed = Clock;
	Made.Fleet = static_cast<uint8>(Makes);
	if (Class == FSpaceOrder::EClass::Capital)
	{
		Made.Name = FString::Printf(TEXT("%s %s"), Buyer == ESpaceFaction::Commonwealth ? TEXT("CWS") : TEXT("the"), CapitalNames[Roll() % UE_ARRAY_COUNT(CapitalNames)]);
		Tell(FString::Printf(TEXT("The %s have laid down a capital ship, %s, at %s."), FSpaceFactions::Info(Buyer).Short, *Made.Name, *NameOf(Best)), Clock, Best, Factions);
	}
	Book.Add(Made);
	return true;
}

void FSpaceWorld::BuildShips(const double Hours, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	// Each yard works one order at a time, oldest first: a share of the labour for each share of the components it can
	// put in. An order waits while its components are not there: that is what hauling them in is for.
	TMap<int32, int32> Slips;
	for (int32 Index = 0; Index < Book.Num(); ++Index)
	{
		FSpaceOrder& Each = Book[Index];
		const FSpaceSettlement* Yard = Settlement(Each.Yard);
		int32& Used = Slips.FindOrAdd(Each.Yard);
		if (!Yard || Used >= 3 || UnderSiege(Each.Yard))
		{
			continue;
		}
		++Used;
		const double Pace = 0.6 + 0.4 * Yard->Prosperity / 100.0;
		double Step = FMath::Min(Hours * Pace, Each.Hours);
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			if (Each.Need[Good] <= 0.0)
			{
				continue;
			}
			const double PerHour = Each.Need[Good] / FMath::Max(Each.Hours, 0.01);
			const FSpaceStock* Here = StockOf(Economy, Each.Yard, static_cast<ESpaceGood>(Good));
			Step = FMath::Min(Step, Here ? Here->Stock / PerHour : 0.0);
		}
		if (Step <= 0.0)
		{
			continue;
		}
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			if (Each.Need[Good] > 0.0)
			{
				const double Spent = Each.Need[Good] / FMath::Max(Each.Hours, 0.01) * Step;
				if (FSpaceStock* Here = StockOf(Economy, Each.Yard, static_cast<ESpaceGood>(Good)))
				{
					Here->Stock = FMath::Max(Here->Stock - Spent, 0.0);
				}
				Each.Need[Good] = FMath::Max(Each.Need[Good] - Spent, 0.0);
			}
		}
		Each.Hours -= Step;
		if (Each.Hours > 0.01)
		{
			continue;
		}
		// Done: handed over, and the yard's owners paid.
		RealmOf(Factions.Owner(Each.Yard)).Treasury += Each.Price;
		++Delivered;
		switch (Each.Class)
		{
		case FSpaceOrder::EClass::Freighters:
		{
			FSpaceFleet& Made = NewFleet(static_cast<FSpaceFleet::EKind>(Each.Fleet), Each.Buyer, Each.bPlayers && Each.Home >= 0 ? Each.Home : Each.Yard, 2);
			if (Each.bPlayers)
			{
				// The player's: they set off from the yard for their home port, and trade from there.
				Made.bPlayers = true;
				Made.Capacity = 24 * 2;
				Made.Purse = 3000;
				Made.Name = FString::Printf(TEXT("Your freighters (%s)"), *Made.Captain);
				Made.At = Each.Yard;
				Tell(FString::Printf(TEXT("YOUR FREIGHTERS ARE READY AT %s, BOUND FOR %s"), *NameOf(Each.Yard).ToUpper(), *NameOf(Made.Home).ToUpper()), Clock, Each.Yard, Factions);
			}
			break;
		}
		case FSpaceOrder::EClass::Patrol: NewFleet(FSpaceFleet::EKind::Patrol, Each.Buyer, Each.Yard, 2); break;
		case FSpaceOrder::EClass::Frigates: RealmOf(Each.Buyer).Reserve += 5.0; break;
		case FSpaceOrder::EClass::Capital:
		{
			FSpaceFleet& Flagship = NewFleet(FSpaceFleet::EKind::Patrol, Each.Buyer, Each.Yard, 1);
			Flagship.Strength = 15.0;
			Flagship.Name = Each.Name;
			Flagship.Home = Realm(Each.Buyer).Capital >= 0 ? Realm(Each.Buyer).Capital : Each.Yard;
			Tell(FString::Printf(TEXT("%s, a capital ship of the %s, has left the slips at %s."), *Each.Name, FSpaceFactions::Info(Each.Buyer).Short, *NameOf(Each.Yard)), Clock,
				Each.Yard, Factions);
			break;
		}
		default: break;
		}
		Book.RemoveAt(Index--);
	}
}

void FSpaceWorld::Arm(FSpaceFactions& Factions)
{
	for (int32 Index = 0; Index < FactionCount; ++Index)
	{
		const ESpaceFaction Me = static_cast<ESpaceFaction>(Index);
		FSpaceRealm& Mine = Realms[Index];
		if (!MakesWar(Me) || Mine.Capital < 0)
		{
			continue;
		}
		const bool bWar = Mine.Target >= 0;
		int32 OnOrder = 0;
		bool bCapitalBuilding = false;
		for (const FSpaceOrder& Each : Book)
		{
			OnOrder += Each.Buyer == Me && Each.Class == FSpaceOrder::EClass::Frigates ? 1 : 0;
			bCapitalBuilding |= Each.Buyer == Me && Each.Class == FSpaceOrder::EClass::Capital;
		}
		// Frigates for a realm at war, or to keep a reserve; now and then a capital ship for the galaxy's government.
		if ((bWar || Mine.Reserve < 8.0) && OnOrder < (bWar ? 2 : 1) && Mine.Treasury > 30000)
		{
			Order(Me, FSpaceOrder::EClass::Frigates, Factions);
		}
		if (Mine.Kind == ESpacePolity::Government && !bCapitalBuilding && Mine.Treasury > 150000)
		{
			Order(Me, FSpaceOrder::EClass::Capital, Factions);
		}
	}
}

// --- work for the player, from what is going on ---------------------------------------------------------------------
//
// Not a random table: a place whose people are going short posts the goods it needs at a price that hurts its owners; a
// pirate fleet lying in wait in Helion has a bounty put on it, its own ships the targets; a siege of one of Helion's
// places has the besieged paying for every besieging ship brought down. When the reason goes, so does the work (unless
// someone has taken it).

void FSpaceWorld::PostWork(FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	const int32 Hours = 24;
	// (Work is posted where the player can take it: Helion, and the system they are in.)
	const int32 Here = Local();
	for (const FSpaceSettlement& Town : Towns)
	{
		if ((Town.Star != Home && Town.Star != Here) || !Economy.MarketAt(Town.Place))
		{
			continue;
		}
		const ESpaceFaction Owner = Factions.Owner(Town.Place);
		for (const ESpaceGood Need_ : {ESpaceGood::Produce, ESpaceGood::Water, ESpaceGood::Medicine, ESpaceGood::Machinery, ESpaceGood::Electronics, ESpaceGood::FuelCells, ESpaceGood::Alloys})
		{
			const int32 Good = I(Need_);
			const int32 Key = 100000 + Town.Place * 32 + Good;
			if (Town.Short[Good] < 0.3)
			{
				if (Town.Short[Good] < 0.1)
				{
					Economy.Withdraw(Key);
				}
				continue;
			}
			FSpaceJob Job;
			Job.Kind = FSpaceJob::EKind::Supply;
			Job.From = Town.Place;
			Job.To = Town.Place;
			Job.Good = Need_;
			Job.Tonnes = FMath::Clamp(FMath::RoundToInt32(Town.Population * Need[Good] * 8.0), 4, 16);
			Job.Reward = FMath::RoundToInt32(Job.Tonnes * FSpaceEconomy::Good(Need_).BasePrice * (2.2 + 2.0 * Town.Short[Good])) + 300;
			Job.Deadline = Economy.Now() + Hours * Hour * 1.5;
			Job.Giver = Owner < ESpaceFaction::Count ? I(Owner) : -1;
			Job.WorldKey = Key;
			Job.Title = FString::Printf(TEXT("Relief: %d t of %s for %s"), Job.Tonnes, *FString(FSpaceEconomy::Good(Need_).Name).ToLower(), *NameOf(Town.Place));
			Job.Text = FString::Printf(TEXT("The place is running short (%.0f%% short). The %s will pay well over the market for it, delivered here."), Town.Short[Good] * 100.0,
				FSpaceFactions::Info(Owner).Short);
			Economy.Post(Job);
		}
	}
	// Yards with an order held up for want of a component: its buyer pays well over the market for it brought to the slips.
	// (Two at a time from a yard at most; withdrawn when the slips have enough, or the order is done.)
	TSet<int32> SlipWork;
	TMap<int32, int32> PerYard;
	for (const FSpaceOrder& Each : Book)
	{
		const FSpaceSettlement* Yard = Settlement(Each.Yard);
		if (!Yard || (Yard->Star != Home && Yard->Star != Here) || !Economy.MarketAt(Each.Yard) || UnderSiege(Each.Yard))
		{
			continue;
		}
		for (int32 Good = 0; Good < GoodCount; ++Good)
		{
			const FSpaceStock* There = StockOf(Economy, Each.Yard, static_cast<ESpaceGood>(Good));
			const double Have = There ? There->Stock : 0.0;
			const int32 Key = 600000 + Each.Id * 32 + Good;
			if (Each.Need[Good] < 1.0 || Have >= FMath::Min(Each.Need[Good], 6.0))
			{
				continue;
			}
			int32& Posted = PerYard.FindOrAdd(Each.Yard);
			if (Posted >= 2 && !Economy.Posted(Key))
			{
				continue;
			}
			++Posted;
			SlipWork.Add(Key);
			const ESpaceGood Part = static_cast<ESpaceGood>(Good);
			static const TCHAR* Kinds[] = {TEXT("freighters"), TEXT("patrol craft"), TEXT("frigates"), TEXT("capital ship")};
			const TCHAR* What = Kinds[FMath::Clamp(static_cast<int32>(Each.Class), 0, 3)];
			FSpaceJob Job;
			Job.Kind = FSpaceJob::EKind::Supply;
			Job.From = Each.Yard;
			Job.To = Each.Yard;
			Job.Good = Part;
			Job.Tonnes = FMath::Clamp(FMath::CeilToInt32(Each.Need[Good] - Have), 2, 16);
			Job.Reward = FMath::RoundToInt32(Job.Tonnes * FSpaceEconomy::Good(Part).BasePrice * (Each.Class == FSpaceOrder::EClass::Capital ? 1.6 : 1.35)) + 250;
			Job.Deadline = Economy.Now() + Hours * Hour * 2.0;
			Job.Giver = Each.Buyer < ESpaceFaction::Count ? I(Each.Buyer) : -1;
			Job.WorldKey = Key;
			Job.Title = FString::Printf(TEXT("For the slips: %d t of %s to %s"), Job.Tonnes, *FString(FSpaceEconomy::Good(Part).Name).ToLower(), *NameOf(Each.Yard));
			Job.Text = Each.bPlayers ? FString::Printf(TEXT("Your own %s are on the slips here, waiting on %s. Bring it and the yard pays you for it."), What,
				*FString(FSpaceEconomy::Good(Part).Name).ToLower())
				: FString::Printf(TEXT("The %s's %s%s on the slips here %s waiting on %s. Delivered here, it is paid for well over the market."), FSpaceFactions::Info(Each.Buyer).Short,
				What, Each.Name.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (the %s)"), *Each.Name), Each.Class == FSpaceOrder::EClass::Capital ? TEXT("is") : TEXT("are"),
				*FString(FSpaceEconomy::Good(Part).Name).ToLower());
			Economy.Post(Job);
		}
	}
	Economy.WithdrawUnless(600000, 699999, SlipWork);
	// Pirate fleets loose in Helion, and hosts besieging its places: bounties on them, posted at a port of whoever minds most.
	TSet<int32> Loose;
	for (const FSpaceFleet& Each : Ships)
	{
		const bool bPirates = IsPirate(Each.Faction) && Each.State == FSpaceFleet::EState::Working;
		const bool bBesieging = Each.State == FSpaceFleet::EState::Besieging;
		const int32 Star = StarOf(Each.At);
		if (!(bPirates || bBesieging) || (Star != Home && Star != Here) || Each.Ships <= 0)
		{
			continue;
		}
		const int32 Key = 200000 + Each.Id;
		Loose.Add(Key);
		// (In Helion the Concord pays for pirates; elsewhere whoever holds the system's greatest place.)
		const ESpaceFaction Payer = bBesieging ? Factions.Owner(Each.At) : Star == Home ? ESpaceFaction::Concord : Galaxy[Star].Controller;
		int32 Board = Realm(Payer).Capital;
		if (!Settlement(Board) || !Economy.MarketAt(Board) || UnderSiege(Board) || StarOf(Board) != Star)
		{
			Board = Star == Home ? FSpaceSystem::Station : -1;
			for (const FSpaceSettlement& Port : Towns)
			{
				Board = Board < 0 && Port.Star == Star && Economy.MarketAt(Port.Place) && !UnderSiege(Port.Place) ? Port.Place : Board;
			}
		}
		if (!Economy.MarketAt(Board))
		{
			continue;
		}
		FSpaceJob Job;
		Job.Kind = FSpaceJob::EKind::Bounty;
		Job.From = Board;
		Job.To = Each.At;
		Job.Targets = Each.Ships;
		Job.Fleet = Each.Id;
		Job.Reward = (bBesieging ? 2200 : 1500) * Each.Ships;
		Job.Deadline = Economy.Now() + Hour * 30.0;
		Job.Giver = Payer < ESpaceFaction::Count ? I(Payer) : -1;
		Job.WorldKey = Key;
		Job.Title = bBesieging ? FString::Printf(TEXT("Break the siege of %s: %s, %d ships"), *NameOf(Each.At), *Each.Name, Each.Ships)
			: FString::Printf(TEXT("Bounty: %s at %s, %d ships"), *Each.Name, *NameOf(Each.At), Each.Ships);
		Job.Text = bBesieging ? FString::Printf(TEXT("%s has %s shut in. The %s pay for every one of those ships brought down."), *Each.Captain, *NameOf(Each.At), FSpaceFactions::Info(Payer).Short)
			: FString::Printf(TEXT("They are lying in wait for haulers at %s, led by %s. Every one of their ships brought down is paid for."), *NameOf(Each.At), *Each.Captain);
		Economy.Post(Job);
	}
	// Haulers wanting an escort out of the ports of Helion and of the system the player is in, while pirates are about
	// in that system: two at a time at most.
	const auto PiratesIn = [this](const int32 Star)
	{
		return Ships.ContainsByPredicate([this, Star](const FSpaceFleet& Each)
		{
			return IsPirate(Each.Faction) && Each.State != FSpaceFleet::EState::Gone && (StarOf(Each.At) == Star || (Each.Moving() && StarOf(Each.To) == Star));
		});
	};
	const bool bPiratesHome = PiratesIn(Home);
	const bool bPiratesHere = Local() != Home && Local() >= 0 && PiratesIn(Local());
	int32 Escorts = 0;
	for (const FSpaceFleet& Each : Ships)
	{
		const int32 Key = 300000 + Each.Id;
		const int32 Star = StarOf(Each.At);
		const bool bWaiting = Each.Kind == FSpaceFleet::EKind::Hauler && !Each.bPlayers && Each.State == FSpaceFleet::EState::Docked && (Star == Home || Star == Local())
			&& Economy.MarketAt(Each.At) && Each.Ships > 0;
		const bool bPirates = Star == Home ? bPiratesHome : bPiratesHere;
		if (!bWaiting || !bPirates)
		{
			Economy.Withdraw(Key);
			continue;
		}
		if (Economy.Posted(Key) || Escorts >= 2 || Chance() > 0.15)
		{
			Escorts += Economy.Posted(Key) ? 1 : 0;
			continue;
		}
		++Escorts;
		FSpaceJob Job;
		Job.Kind = FSpaceJob::EKind::Escort;
		Job.From = Each.At;
		Job.To = -1;
		Job.Fleet = Each.Id;
		Job.Reward = 1600 + 700 * Each.Ships;
		Job.Deadline = Economy.Now() + Hour * 10.0;
		Job.Giver = Each.Faction < ESpaceFaction::Count ? I(Each.Faction) : -1;
		Job.WorldKey = Key;
		Job.Title = FString::Printf(TEXT("Escort: %s out of %s"), *Each.Name, *NameOf(Each.At));
		Job.Text = FString::Printf(TEXT("Raiders are about. %s will wait in port for you: see their %d ships out to their cruise point, 80 km out, and you are paid when any of them get there."),
			*Each.Captain, Each.Ships);
		Economy.Post(Job);
	}
	// (Those whose fleets have moved on or gone are taken down, if nobody has taken them up.)
	for (const FSpaceFleet& Each : Ships)
	{
		if (!Loose.Contains(200000 + Each.Id))
		{
			Economy.Withdraw(200000 + Each.Id);
		}
	}
	// And the underground's: arms to carry, works to wreck, prisoners to buy out (SpaceUnderground.cpp); and lords' favours.
	PostMovementWork(Economy, Factions);
	PostLordWork(Economy, Factions);
}

// --- the player as a lord -------------------------------------------------------------------------------------------

void FSpaceWorld::SetPlayer(const ESpaceFaction Sworn, const int32 Rank, FSpaceFactions& Factions)
{
	PlayerRank = Rank;
	FSpaceLord* Me = FindLord(PlayerId);
	if (Sworn >= ESpaceFaction::Count)
	{
		if (Me && Me->Faction < ESpaceFaction::Count)
		{
			// Gone from the realm: their places go back to its ruler to give out again.
			for (FSpaceSettlement& Town : Towns)
			{
				if (Town.Lord == PlayerId)
				{
					Town.Lord = Realm(Me->Faction).Ruler;
				}
			}
			Me->Faction = ESpaceFaction::None;
		}
		return;
	}
	if (!Me)
	{
		FSpaceLord Made;
		Made.Id = NextLord++;
		Made.bPlayer = true;
		Made.Name = TEXT("You");
		Made.Loyalty = 50.0;
		Made.Renown = Renown;
		Nobles.Add(Made);
		PlayerId = Made.Id;
		Me = &Nobles.Last();
	}
	if (Me->Faction != Sworn)
	{
		for (FSpaceSettlement& Town : Towns)
		{
			if (Town.Lord == PlayerId)
			{
				Town.Lord = Realm(Me->Faction).Ruler; // (what was held for the old realm stays with it)
			}
		}
		Me->Faction = Sworn;
	}
}

// --- influence and states ---------------------------------------------------------------------------------------------
//
// As in Elite's background simulation: in every system each power has a share of influence, together 100%. It follows
// what each holds there (its places, by their people and garrisons), what it keeps there (its ships), and what has been
// done for or against it lately (work done for it, its ships lost, raids that came off). Whoever holds a system's greatest
// place controls it. Each system is, now and then, in a state: boom, bust, famine, unrest, or the lockdown its masters
// answer unrest with; and a power that dominates a system reaches into the systems next to it.

const TCHAR* FSpaceWorld::StateName(const ESpaceSystemState State)
{
	static const TCHAR* Names[] = {TEXT("calm"), TEXT("boom"), TEXT("bust"), TEXT("famine"), TEXT("unrest"), TEXT("lockdown")};
	return Names[FMath::Clamp(static_cast<int32>(State), 0, static_cast<int32>(ESpaceSystemState::Count) - 1)];
}

double FSpaceWorld::StatePace(const int32 Star) const
{
	if (!Galaxy.IsValidIndex(Star))
	{
		return 1.0;
	}
	switch (Galaxy[Star].State)
	{
	case ESpaceSystemState::Boom: return 1.12;
	case ESpaceSystemState::Bust: return 0.9;
	case ESpaceSystemState::Famine: return 0.94;
	case ESpaceSystemState::Lockdown: return 0.96;
	default: return 1.0;
	}
}

void FSpaceWorld::Deed(const int32 Place, const ESpaceFaction Who, const double Amount)
{
	const int32 Star = StarOf(Place);
	if (Who >= ESpaceFaction::Count || !Galaxy.IsValidIndex(Star))
	{
		return;
	}
	if (Deeds.Num() != Galaxy.Num())
	{
		Deeds.SetNum(Galaxy.Num());
	}
	Deeds[Star].FindOrAdd(I(Who)) += Amount;
}

void FSpaceWorld::Sway(FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	if (Deeds.Num() != Galaxy.Num())
	{
		Deeds.SetNum(Galaxy.Num());
	}
	for (FSpaceStar& Star : Galaxy)
	{
		// What each power holds and keeps here.
		double Weight[FactionCount] = {};
		double People = 0.0;
		double Better = 0.0;
		double Hungry = 0.0;
		int32 Greatest = -1;
		double GreatestPeople = -1.0;
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Town.Star != Star.Id)
			{
				continue;
			}
			const ESpaceFaction Owner = Factions.Owner(Town.Place);
			if (Owner < ESpaceFaction::Count)
			{
				Weight[I(Owner)] += Town.Population * 0.5 + Town.Garrison;
				// (A member world's government has a say through it too.)
				if (Realm(Owner).Liege < ESpaceFaction::Count)
				{
					Weight[I(Realm(Owner).Liege)] += Town.Population * 0.1;
				}
			}
			People += Town.Population;
			Better += Town.Population * Town.Prosperity;
			Hungry += Town.Population * Town.Short[I(ESpaceGood::Produce)];
			if (Town.Population > GreatestPeople)
			{
				GreatestPeople = Town.Population;
				Greatest = Town.Place;
			}
		}
		for (const FSpaceFleet& Each : Ships)
		{
			if (Each.Faction < ESpaceFaction::Count && Each.State != FSpaceFleet::EState::Gone && StarOf(Each.Moving() ? Each.To : Each.At) == Star.Id)
			{
				Weight[I(Each.Faction)] += Each.Strength * 2.0;
			}
		}
		double Total = 0.0;
		for (const double Each : Weight)
		{
			Total += Each;
		}
		// Influence moves a third of the way each day toward what is held and kept, plus what has been done there lately.
		double Sum = 0.0;
		for (int32 Index = 0; Index < FactionCount; ++Index)
		{
			const double* Done = Deeds[Star.Id].Find(Index);
			Star.Sway[Index] = FMath::Max(Star.Sway[Index] * 0.67 + (Total > 0.0 ? Weight[Index] / Total : 0.0) * 0.33 + (Done ? *Done : 0.0), 0.0);
			Sum += Star.Sway[Index];
		}
		for (double& Each : Star.Sway)
		{
			Each = Sum > 0.0 ? Each / Sum : 0.0;
		}
		for (TPair<int32, double>& Each : Deeds[Star.Id])
		{
			Each.Value *= 0.5; // (what was done lately is felt for a few days)
		}
		Star.Controller = Greatest >= 0 ? Factions.Owner(Greatest) : ESpaceFaction::None;
		// What the system is going through.
		const double Prosperity = People > 0.0 ? Better / People : 50.0;
		const double Famine = People > 0.0 ? Hungry / People : 0.0;
		double PirateSway = 0.0;
		for (int32 Index = 0; Index < FactionCount; ++Index)
		{
			PirateSway += IsPirate(static_cast<ESpaceFaction>(Index)) ? Star.Sway[Index] : 0.0;
		}
		const bool bMasters = Star.Controller < ESpaceFaction::Count && MakesWar(Star.Controller);
		// (And how angry its people are: see SpaceUnderground.cpp.)
		double Angry = 0.0;
		double Folk = 0.0;
		for (const FSpaceSettlement& Town : Towns)
		{
			if (Town.Star == Star.Id)
			{
				Angry += Town.Unrest * Town.Population;
				Folk += Town.Population;
			}
		}
		const double Temper = Folk > 0.0 ? Angry / Folk : 0.0;
		ESpaceSystemState Next = Famine > 0.35 ? ESpaceSystemState::Famine
			: (PirateSway > 0.2 || Prosperity < 25.0 || Temper > 58.0) ? ESpaceSystemState::Unrest
			: Prosperity < 40.0 ? ESpaceSystemState::Bust
			: Prosperity > 80.0 ? ESpaceSystemState::Boom : ESpaceSystemState::None;
		// Unrest that goes on, under masters who can, is clamped down on.
		if (Next == ESpaceSystemState::Unrest && bMasters && (Star.State == ESpaceSystemState::Unrest || Star.State == ESpaceSystemState::Lockdown)
			&& Clock - Star.StateSince > Day * 1.5)
		{
			Next = ESpaceSystemState::Lockdown;
		}
		if (Next != Star.State)
		{
			Star.State = Next;
			Star.StateSince = Clock;
			if (Next != ESpaceSystemState::None)
			{
				static const TCHAR* Words[] = {TEXT(""), TEXT("is booming"), TEXT("has fallen on hard times"), TEXT("is in the grip of famine"), TEXT("is in unrest"),
					TEXT("is under lockdown")};
				Tell(FString::Printf(TEXT("The %s system %s."), *Star.Name, Words[static_cast<int32>(Next)]), Clock, Greatest, Factions);
			}
		}
	}
	// A power that dominates a system reaches into the next ones: a foothold where it had none.
	for (const FSpaceStar& Star : Galaxy)
	{
		for (int32 Index = 0; Index < FactionCount; ++Index)
		{
			if (Star.Sway[Index] < 0.6 || !FSpaceFactions::Exists(static_cast<ESpaceFaction>(Index)) || Chance() > 0.3)
			{
				continue;
			}
			for (const int32 Next : Star.Lanes)
			{
				if (Galaxy[Next].Sway[Index] < 0.03)
				{
					Deeds[Next].FindOrAdd(Index) += 0.08;
					Tell(FString::Printf(TEXT("The %s are reaching into %s."), FSpaceFactions::Info(static_cast<ESpaceFaction>(Index)).Short, *Galaxy[Next].Name), Clock, -1, Factions);
					break;
				}
			}
		}
	}
	(void)Economy;
}

bool FSpaceWorld::BuyFreighters(const int32 HomePlace, FSpaceEconomy& Economy, FSpaceFactions& Factions)
{
	// The nearest yard that will build for an independent.
	int32 Best = -1;
	int32 BestJumps = 99;
	for (const FSpaceSettlement& Town : Towns)
	{
		if (Town.Kind == ESpaceTownKind::Yard && !UnderSiege(Town.Place) && Jumps(StarOf(HomePlace), Town.Star) < BestJumps)
		{
			BestJumps = Jumps(StarOf(HomePlace), Town.Star);
			Best = Town.Place;
		}
	}
	if (Best < 0 || !Economy.Spend(FreighterPrice))
	{
		return false;
	}
	FSpaceOrder Made;
	Made.Id = NextOrder++;
	Made.Class = FSpaceOrder::EClass::Freighters;
	Made.Buyer = ESpaceFaction::None;
	Made.Yard = Best;
	Made.Need[I(ESpaceGood::Plating)] = 8.0;
	Made.Need[I(ESpaceGood::Drives)] = 3.0;
	Made.Need[I(ESpaceGood::Electronics)] = 1.5;
	Made.Hours = 16.0;
	Made.Price = FreighterPrice / 2; // (what the yard's owners make on it; the rest went on the materials)
	Made.Placed = Clock;
	Made.Fleet = static_cast<uint8>(FSpaceFleet::EKind::Hauler);
	Made.bPlayers = true;
	Made.Home = HomePlace;
	Book.Add(Made);
	Tell(FString::Printf(TEXT("YOU HAVE ORDERED A PAIR OF FREIGHTERS AT %s"), *NameOf(Best).ToUpper()), Clock, Best, Factions);
	return true;
}

int32 FSpaceWorld::SellFreighters(const int32 FleetId)
{
	FSpaceFleet* Each = FindFleet(FleetId);
	if (!Each || !Each->bPlayers || Each->State == FSpaceFleet::EState::Gone)
	{
		return 0;
	}
	const int32 Got = FreighterPrice / 2 * Each->Ships / 2 + FMath::Max(Each->Purse, 0);
	Each->State = FSpaceFleet::EState::Gone;
	return Got;
}

// --- the player's own places --------------------------------------------------------------------------------------

int32 FSpaceWorld::HolderShare(const FSpaceSettlement& Town) const
{
	const int32 Tax = FMath::RoundToInt32(Town.Population * Town.Prosperity / 100.0 * 40.0);
	return FMath::RoundToInt32(Tax / 3.0 * (Town.Tax == 0 ? 0.6 : Town.Tax == 2 ? 1.5 : 1.0));
}

void FSpaceWorld::SetTax(const int32 Place, const int32 Level)
{
	if (FSpaceSettlement* Town = TownAt(Place))
	{
		Town->Tax = FMath::Clamp(Level, 0, 2);
	}
}

bool FSpaceWorld::Fortify(const int32 Place, FSpaceEconomy& Economy)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (!Town || !IsPlayers(Place) || Town->GarrisonMax >= 80.0 || !Economy.Spend(FortifyPrice))
	{
		return false;
	}
	// More guns on the walls and ships in the dock: they are there at once, and made good after a siege to the new strength.
	Town->GarrisonMax += 4.0;
	Town->Garrison += 4.0;
	return true;
}

bool FSpaceWorld::Enlarge(const int32 Place, const ESpaceWorks Works, FSpaceEconomy& Economy)
{
	FSpaceSettlement* Town = TownAt(Place);
	if (!Town || !IsPlayers(Place) || Town->Works[I(Works)] <= 0.0 || !Economy.Spend(EnlargePrice))
	{
		return false;
	}
	Town->Works[I(Works)] += FMath::Max(Town->Works[I(Works)] * 0.2, 0.5);
	return true;
}
