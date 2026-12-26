#pragma once

#include "CoreMinimal.h"
#include "SpaceEconomy.h"
#include "SpaceFactions.h"
#include "PlanetTypes.h"

class FJsonObject;
class FSpaceSystem;

/**
 * The world as it goes on by itself, seen or not: the system's working life and its politics.
 *
 * Every place that is lived in has a population that eats, drinks and wears things out, and works
 * (farms, wells, ice cutters, mines, a smelter, a gas plant, fabs, workshops, a clinic) that turn
 * what is in its warehouses into other things. Nothing comes from nowhere: water is cut from ice or
 * drawn from wells, ore is dug, alloys are smelted from ore, and what one place makes another must
 * have carried to it. The carrying is done by fleets that fly the lanes between places with real
 * holds: haulers buy where a thing is cheap and sell where it is dear, miners dig the rock fields
 * down and sell the ore. A place that gets what it needs grows and prospers; one that goes short
 * declines, and its works slow.
 *
 * Above that, each faction is a realm with a ruler, lords and a treasury. The lords hold its places
 * as fiefs, raise fleets of their own, patrol, and when their realm is at war gather to besiege the
 * enemy's places; a place whose garrison is beaten goes to the besiegers. Lords beaten in battle may
 * be taken and held for ransom; a lord passed over or ill used grows cold toward their ruler, and may
 * go over to another realm with whatever they hold. Wars are declared over grievances and greed, and
 * end when one side or both have had enough.
 *
 * Nothing here knows about Unreal's world. The game calls Tick with the economy (whose markets are
 * the places' warehouses), the factions (who owns what, who is at war) and the system (where things
 * are), and asks where the fleets are so that the ones near the player can be shown as ships.
 */

/** What a place can do with its hands. */
enum class ESpaceWorks : uint8
{
	Wells,        // water from the ground
	Farm,         // produce, from water
	IceCutter,    // water ice cut from the ground of an airless world
	OreDig,       // ferrite dug on the spot
	LumeniteDig,  // lumenite dug on the spot
	Smelter,      // alloys, from ore and fuel
	GasPlant,     // fuel cells, from the giant's gas
	Electrolysis, // fuel cells, from water
	Fab,          // electronics, from lumenite and alloys
	Workshop,     // machine parts, from alloys and ore
	Clinic,       // medicine, from produce and electronics
	Atelier,      // luxuries, from lumenite and produce
	Foundry,      // hull plating, from alloys
	DriveWorks,   // drive assemblies, from alloys, electronics and lumenite
	Armoury,      // ordnance, from alloys, electronics and fuel
	Count,
};

struct FSpaceWorksInfo
{
	const TCHAR* Name;
	ESpaceGood Out;
	ESpaceGood In[3];
	double PerTonne[3]; // tonnes of each input used for every tonne made; 0 = none
};

/** What kind of place a settlement is: it decides its works, its people and what it trades. */
enum class ESpaceTownKind : uint8
{
	Helion,     // one of the home system's own places, made by hand
	Capital,    // the seat of a government: many people, fine trades
	Industry,   // smelters, workshops, foundries
	Farming,    // fields and wells, feeding its neighbours
	Mining,     // a colony on a rich rock
	GasWorks,   // skimming a giant for fuel
	Yard,       // a shipyard: ships built from components
	Trade,      // a station where lanes meet
	Haven,      // a pirates' hole
	Outpost,    // a few hundred on the frontier
	Count,
};

/** What sort of power a realm is: it decides what it may do (who declares war, who builds what). */
enum class ESpacePolity : uint8 { Local, Government, Member, State, Corporation, Guild, Pirates, Rebels };

/** What a system is going through (as in Elite's background simulation): it changes its works, its people and its lanes. */
enum class ESpaceSystemState : uint8
{
	None,
	Boom,      // well fed and well off: its works run faster
	Bust,      // hard times: its works run slower
	Famine,    // its people are going hungry: relief pays, and its works slow
	Unrest,    // pirates have a hold, or its people are desperate: the lanes are dangerous, the garrisons slow to mend
	Lockdown,  // its masters have clamped down on unrest: raiders are hunted, trade is choked a little
	Count,
};

/** A star system of the galaxy: where it is, its sector, and the hyperlanes out of it. */
struct FSpaceStar
{
	int32 Id = 0;
	FString Name;
	int32 Sector = 0;
	double X = 0.0;          // light years
	double Y = 0.0;
	TArray<int32> Lanes;     // the stars it has hyperlanes to
	bool bHome = false;      // Helion, the system the player is in
	double Sway[static_cast<int32>(ESpaceFaction::Count)] = {}; // each power's share of influence here (0 to 1, together 1)
	ESpaceFaction Controller = ESpaceFaction::None;              // whoever holds its greatest place
	ESpaceSystemState State = ESpaceSystemState::None;
	double StateSince = 0.0;
};

struct FSpaceSector
{
	FString Name;
	bool bCore = false;
	bool bFrontier = false;
};

/** A place people live in, seen as a working place. */
struct FSpaceSettlement
{
	int32 Place = -1;
	int32 Star = -1;           // the system it is in
	ESpaceTownKind Kind = ESpaceTownKind::Helion;
	bool bOwnStock = false;    // its warehouses are its own (a place of another system), not one of the economy's markets
	FSpaceStock Goods[static_cast<int32>(ESpaceGood::Count)]; // those warehouses
	double Population = 10.0;  // thousands
	double Prosperity = 60.0;  // 0 to 100: how well off it is; its works run faster, it pays more tax
	double Garrison = 6.0;     // strength of what defends it (a fighter is about 1)
	double GarrisonMax = 6.0;
	double SiegeSince = 0.0;   // when the siege now going on began (0 if none)
	double Works[static_cast<int32>(ESpaceWorks::Count)] = {}; // tonnes an hour of each, at full prosperity
	double Short[static_cast<int32>(ESpaceGood::Count)] = {};  // how much of each its people went without this last day (share of need)
	int32 Lord = -1;           // whose fief it is (a lord's id), or -1
	bool bCapital = false;
	int32 Tax = 1;             // 0 light, 1 usual, 2 heavy: set by whoever holds it
	double LastMade[static_cast<int32>(ESpaceGood::Count)] = {}; // tonnes an hour, as it was last worked out (for the market page)
	double LastUsed[static_cast<int32>(ESpaceGood::Count)] = {};
	// --- what its people think, and what is done about it in the dark (SpaceUnderground.cpp) ---
	ESpaceFaction Native = ESpaceFaction::None; // whose it was when the world began: rule by anyone else is occupation
	double Unrest = 10.0;      // 0 to 100: how angry its people are
	double Cells = 0.0;        // the underground's strength here, in the units of a garrison
	int32 CellsFor = -1;       // the movement its cells answer to (-1: loose, nobody's yet)
	double Watch = 10.0;       // 0 to 100: how closely its holder's security watches it
	double Heat = 0.0;         // arrests and killings lately, remembered (fades)
	int32 Held = 0;            // people held in its cells as members of the underground
	double StrikeUntil = 0.0;  // its works half stopped by a strike until then
	double WreckedUntil = 0.0; // its works stopped by sabotage until then
	// --- what befalls it (SpaceEvents.cpp) ---
	double SickUntil = 0.0;    // an outbreak: it wants four times the medicine, and loses people without it
	double PlentyUntil = 0.0;  // a bumper harvest: its farms make half as much again
	FString Sickness;          // the name of what is going round
};

/**
 * A movement against a power: first an underground of cells in its places, fed by the anger of their people and
 * hunted by the power's security; strong enough, it rises, takes places in arms and fights for them as a realm of its
 * own. It has a name, a cause and a leader, funds and arms, and the player may join it or lead one of their own.
 */
struct FSpaceMovement
{
	enum class EKind : uint8 { Popular, Separatist, Players };

	int32 Id = 0;
	EKind Kind = EKind::Popular;
	ESpaceFaction Faction = ESpaceFaction::None; // its own banner (a generated faction slot)
	ESpaceFaction Against = ESpaceFaction::None; // the power it means to throw off
	FString Name;               // "the Vesta Liberation Front"
	FString Short;              // "Front"
	FString Cause;              // what it says it is for
	FLinearColor Colour = FLinearColor::Red;
	int32 Leader = -1;          // a lord: the one who leads it
	int32 Home = -1;            // the place it began in
	int32 Funds = 0;
	int32 Arms = 0;             // tonnes of ordnance hidden away for the day
	double Founded = 0.0;
	bool bOpen = false;         // in open revolt: it holds places, and is at war for them
	bool bGone = false;         // crushed, or come to an end
	double QuietSince = 0.0;    // since when it has had neither cells nor places
	int32 Risings = 0;
	int32 Sabotage = 0;
	int32 Arrested = 0;
	bool bPlayerSworn = false;  // (what it thinks of the player is the player's standing with its banner)
	bool bPlayerLeads = false;
};

/** Works a company owns at a place: its share of what the place's works make, and what that earns it. */
struct FSpaceHolding
{
	int32 Id = 0;
	ESpaceFaction Owner = ESpaceFaction::None;
	int32 Place = -1;
	ESpaceWorks Works = ESpaceWorks::Wells;
	double Level = 0.0;         // tonnes an hour, at full pace
	int32 Yesterday = 0;        // what it made its owner the last day
	int32 Earned = 0;           // in all
};

/** Something a company is building: works at a place, or an outpost of its own by a field. Built as its materials come in. */
struct FSpaceProject
{
	enum class EKind : uint8 { Works, Outpost };

	int32 Id = 0;
	EKind Kind = EKind::Works;
	ESpaceFaction Owner = ESpaceFaction::None;
	int32 Place = -1;           // works: where; an outpost: the place its materials are bought at
	int32 Field = -1;           // an outpost: the field it is by
	ESpaceWorks Works = ESpaceWorks::Wells;
	ESpaceTownKind Town = ESpaceTownKind::Mining;
	double Level = 0.0;
	FString Name;
	double Need[static_cast<int32>(ESpaceGood::Count)] = {}; // tonnes still to go into it
	double Hours = 0.0;         // labour still to do
	double Started = 0.0;
};

/** Someone working in secret at a place: for a power's security (an informer), or for a movement. */
struct FSpaceAgent
{
	enum class EKind : uint8 { Informer, Organiser, Saboteur };

	int32 Id = 0;
	FString Name;
	EKind Kind = EKind::Informer;
	ESpaceFaction Master = ESpaceFaction::None; // an informer's: the power they report to
	int32 Movement = -1;        // an organiser's or saboteur's: the movement they work for
	int32 Place = -1;
	double Cover = 1.0;         // 1 unsuspected .. 0 known
	bool bPlayers = false;      // the player's own contact
	double Since = 0.0;
};

/** A drift of rock and ice that can be mined: what is left in it, and how quickly it is found again. */
struct FSpaceField
{
	int32 Place = -1;
	int32 Star = -1;
	double Reserve[static_cast<int32>(ESpaceGood::Count)] = {};
	double Rich[static_cast<int32>(ESpaceGood::Count)] = {}; // what it holds when nobody has mined it
};

/** A group of ships going about the same business. */
struct FSpaceFleet
{
	enum class EKind : uint8 { Hauler, Miner, Patrol, Raider, Host };
	enum class EState : uint8 { Docked, Travelling, Working, Besieging, Gone };

	int32 Id = 0;
	EKind Kind = EKind::Hauler;
	EState State = EState::Docked;
	ESpaceFaction Faction = ESpaceFaction::None;
	FString Name;            // "Combine haulers", "Lord Ashby's host"
	int32 Built = 0;         // a ship order: the yard place building it (see FSpaceOrder)
	FString Captain;         // who leads it
	int32 Lord = -1;         // a host's lord
	int32 Ships = 2;
	double Strength = 2.0;   // what it fights with
	double Hurt = 0.0;       // 0 to 1: how badly knocked about it is
	int32 Home = -1;
	int32 At = -1;           // where it is when not travelling
	int32 From = -1;         // the lane it is on
	int32 To = -1;
	double Leg = 0.0;        // 0 to 1 along the lane
	double LegSeconds = 100.0;
	double Wait = 0.0;       // seconds left of what it is doing where it is
	int32 Cargo[static_cast<int32>(ESpaceGood::Count)] = {};
	int32 Capacity = 40;     // tonnes
	int32 Purse = 3000;      // a trader's own money
	ESpaceGood Plan = ESpaceGood::Count; // what a trader is carrying to sell, or a miner went to dig
	int32 Sold = 0;          // tonnes sold in all (for the record)
	int32 Shown = 0;         // the game is showing it as ships (how many ships it put up)
	bool bPlayers = false;   // the player's own freighters: they trade for the player, and send the takings home
	int32 Earned = 0;        // what they have sent the player in all
	double Loose = 0.0;      // ore cut toward the next whole tonne
	int32 Goal = -1;         // the player's host: the enemy place they have sent it against
	TArray<int32> Only;      // the player's orders to their own: trade only between these places (none: anywhere they may)
	TArray<int32> Avoid;     // and never go to these

	int32 Held() const
	{
		int32 Sum = 0;
		for (const int32 Each : Cargo)
		{
			Sum += Each;
		}
		return Sum;
	}
	bool Moving() const { return State == EState::Travelling; }
};

/** Someone who holds land or leads ships for a realm. */
struct FSpaceLord
{
	int32 Id = 0;
	FString Name;
	ESpaceFaction Faction = ESpaceFaction::None;
	bool bRuler = false;
	int32 Fleet = -1;        // the host they lead, if they have one out
	int32 Honour = 0;        // -50 to 50: keeps their word, spares the beaten
	int32 Valour = 50;       // 0 to 100: how readily they fight
	int32 Greed = 50;        // 0 to 100: how much they want land and money
	double Loyalty = 40.0;   // -100 to 100: how they feel about their ruler
	double Opinion = 0.0;    // -100 to 100: how they feel about the player
	int32 Renown = 100;      // the bigger, the more ships will follow them
	int32 Purse = 2000;
	ESpaceFaction HeldBy = ESpaceFaction::None; // taken in battle and held, by whom
	int32 HeldAt = -1;
	double FreeAt = 0.0;     // when they will get free if nobody pays
	int32 Ransom = 0;
	double RestUntil = 0.0;  // back home to refit until then
	int32 Battles = 0;
	int32 Won = 0;
	int32 Fiefs = 0;         // places held (worked out)
	bool bPlayer = false;    // the player, once sworn to a realm: a lord like the rest, who holds land and is paid from it
	// --- as a person (SpaceLords.cpp) ---
	enum class EFavour : uint8 { None, Money, Goods };
	EFavour Favour = EFavour::None; // what they would have of the player, if anything
	int32 FavourPlace = -1;  // goods: where they are wanted
	ESpaceGood FavourGood = ESpaceGood::Produce;
	int32 FavourAmount = 0;  // credits, or tonnes
	double FavourUntil = 0.0;
	int32 Gifts = 0;         // what the player has given them, in all (credits)
	double LastAudience = 0.0;
	// --- their house (SpaceHouses.cpp) ---
	int32 Spouse = -1;       // whom they are married to: a lord's id (the player is a lord too, once sworn); -2 the player unsworn; -1 nobody
	double LastCourted = 0.0;
};

/** A ruler's feast at their seat: a few days of the realm's lords (and friends of the realm) gathered there. */
struct FSpaceFeast
{
	ESpaceFaction Host = ESpaceFaction::None;
	int32 Place = -1;
	double Until = 0.0;
	TArray<int32> Guests;    // lords there
};

/** What a realm is doing, and what it can pay for. */
struct FSpaceRealm
{
	ESpaceFaction Faction = ESpaceFaction::None;
	ESpacePolity Kind = ESpacePolity::Local;
	ESpaceFaction Liege = ESpaceFaction::None; // a member state's: the government it owes tribute to
	int32 Haulers = 0;       // fleets of each kind it keeps up (made good as they are lost)
	int32 Miners = 0;
	int32 Patrols = 0;
	int32 Raiders = 0;
	int32 Ruler = -1;
	int32 Treasury = 8000;
	int32 Capital = -1;
	int32 Target = -1;       // the enemy place its lords are to take, at war
	ESpaceFaction Foe = ESpaceFaction::None; // the war it is pressing
	double Weariness = 0.0;  // grows with losses at war, fades in peace
	double Reserve = 0.0;    // warships built and laid up, ready for its lords' hosts (strength)
	double Grievance[static_cast<int32>(ESpaceFaction::Count)] = {}; // what others have done to it lately
	int32 Spymaster = -1;    // the lord who runs its security, if it keeps any
};

/** Ships on order at a yard: built as the components for them are there, and handed over when done. */
struct FSpaceOrder
{
	enum class EClass : uint8 { Freighters, Patrol, Frigates, Capital, Count };

	int32 Id = 0;
	EClass Class = EClass::Freighters;
	ESpaceFaction Buyer = ESpaceFaction::None;
	int32 Yard = -1;           // the place building them
	double Need[static_cast<int32>(ESpaceGood::Count)] = {}; // tonnes of each still to go into them
	double Hours = 0.0;        // the yard's labour still to do
	int32 Price = 0;           // paid to the yard's owners when they are handed over
	double Placed = 0.0;       // when ordered
	FString Name;              // a capital ship's own name
	uint8 Fleet = 0;           // for freighters and patrol craft: the kind of fleet they make (an FSpaceFleet::EKind)
	bool bPlayers = false;     // ordered by the player, to trade for them
	int32 Home = -1;           // where the player's are to work from
};

/** A fight the world has had, for the game to show or tell. */
struct FSpaceClash
{
	int32 Place = -1;        // where (a place, or the lane's nearer end)
	int32 LaneTo = -1;       // the other end of the lane, if it was on one
	ESpaceFaction Winner = ESpaceFaction::None;
	ESpaceFaction Loser = ESpaceFaction::None;
	int32 WinnerLost = 0;
	int32 LoserLost = 0;
	FString Line;
};

class SPACEGAME_API FSpaceWorld
{
public:
	enum : int32 { HourSeconds = FSpaceEconomy::DaySeconds / 24 };

	static const FSpaceWorksInfo& WorksInfo(ESpaceWorks Which);

	/** Sets the world up from the places that exist. Call after the economy and the factions have been built. */
	void Build(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions, uint32 Seed);
	bool IsBuilt() const { return bBuilt; }

	/** Moves time on. */
	void Tick(double DeltaSeconds, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);

	// --- the galaxy ---------------------------------------------------------------------------

	const TArray<FSpaceStar>& Stars() const { return Galaxy; }
	const TArray<FSpaceSector>& Sectors() const { return Regions; }
	int32 HomeStar() const { return Home; }
	/** The system a place is in (-1 for none). */
	int32 StarOf(int32 Place) const;
	/** How many hyperlane jumps between two systems (a large number if there is no way). */
	int32 Jumps(int32 StarA, int32 StarB) const;
	/** Places of the galaxy outside Helion are numbered from here on. */
	enum : int32 { FirstGalaxyPlace = 100 };
	FString PlaceName(int32 Place) const { return NameOf(Place); }

	// --- what there is ----------------------------------------------------------------------

	const TArray<FSpaceSettlement>& Settlements() const { return Towns; }
	/** Makes again the markets of the outposts the company founded (after a kept game is read); the places made. */
	TArray<int32> FoundedMarkets(FSpaceEconomy& Economy) const;
	const FSpaceSettlement* Settlement(int32 Place) const;
	const TArray<FSpaceField>& Fields() const { return Drifts; }
	const FSpaceField* Field(int32 Place) const;
	const TArray<FSpaceFleet>& Fleets() const { return Ships; }
	const TArray<FSpaceOrder>& Orders() const { return Book; }
	static const TCHAR* ClassName(FSpaceOrder::EClass Class);
	int32 ShipsBuilt() const { return Delivered; }
	const FSpaceFleet* Fleet(int32 Id) const;
	/** Goods taken off a fleet's ships (held up and handed over): up to Tonnes, of what it carries most first; what was taken, by good. */
	TArray<TPair<ESpaceGood, int32>> Plunder(int32 FleetId, int32 Tonnes);
	const TArray<FSpaceLord>& Lords() const { return Nobles; }
	const FSpaceLord* Lord(int32 Id) const;
	const FSpaceRealm& Realm(ESpaceFaction Which) const { return Which < ESpaceFaction::Count ? Realms[static_cast<int32>(Which)] : Nobody; }
	/** The lord whose fief a place is, or null. */
	const FSpaceLord* LordOf(int32 Place) const;
	/** Who is besieging a place (their host fleets), if anyone. */
	TArray<const FSpaceFleet*> Besiegers(int32 Place) const;
	bool UnderSiege(int32 Place) const { return Besiegers(Place).Num() > 0; }
	/** The system the player is in, and where its places and lane gates are (the game sets it as the player goes; Helion's are its own). */
	void SetLocal(const int32 Star, const TMap<int32, planet::Vec3d>& Places, const TMap<int32, planet::Vec3d>& Gates) { LocalStar = Star; LocalAt = Places; LaneGates = Gates; }
	int32 Local() const { return LocalStar >= 0 ? LocalStar : Home; }
	/** Where a fleet is now, in metres from the home planet's centre. */
	planet::Vec3d FleetAt(const FSpaceFleet& Each, const FSpaceSystem& System) const;
	/** How long a fleet takes from one place to another (game seconds): along Helion's lanes, or jump by jump between systems. */
	double LaneSeconds(const FSpaceSystem& System, int32 From, int32 To) const;
	/** How dangerous a lane is felt to be lately (0 safe .. 1 deadly), from what has happened on it. */
	double Danger(int32 From, int32 To) const;
	/** The fleets on their way to a place, and what they carry there. */
	TArray<const FSpaceFleet*> Inbound(int32 Place) const;

	/** Fights since last asked (the game tells of them). */
	TArray<FSpaceClash> TakeClashes();
	/** Lines of news for the game to show (wars, sieges, places taken). */
	FString TakeNews();

	// --- what the player does to it -----------------------------------------------------------

	/** A ship of a fleet shown to the player has been destroyed (by anyone); its share of the cargo is lost with it. */
	void ShipLost(int32 FleetId, bool bByPlayer, FSpaceFactions& Factions);
	/** One of a besieged place's garrison, put up as a ship over it and shot down: the garrison a ship the fewer. */
	void GarrisonLost(int32 Place, bool bByPlayer, FSpaceFactions& Factions);
	// --- houses: feasts and marriages (SpaceHouses.cpp) ---
	const TArray<FSpaceFeast>& FeastsNow() const { return Feasts; }
	/** The feast going on at a place, or that a lord is at; null if none. */
	const FSpaceFeast* FeastAt(int32 Place) const;
	const FSpaceFeast* FeastOf(int32 LordId) const;
	/** Where the player is in port (the game tells the world; feasts are attended by being there). */
	void SetPlayerPort(const int32 Place) { PlayerPort = Place; }
	/** Courting a lord at a feast the player is at: once a day each, their opinion warms; done twice, a proposal may be made. */
	FString Court(int32 LordId, FSpaceFactions& Factions);
	/** Why the player cannot ask this lord to marry them now (empty: they can), and asking. */
	FString CannotPropose(int32 LordId, const FSpaceFactions& Factions) const;
	FString Propose(int32 LordId, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	int32 PlayerSpouseId() const { return PlayerSpouse; }
	int32 TimesCourted(const int32 LordId) const { const int32* Found = Courted.Find(LordId); return Found ? *Found : 0; }
	/** How many marriages bind two realms' houses (the player's own among them). */
	int32 Ties(ESpaceFaction A, ESpaceFaction B) const;
	int32 FeastsHeld() const { return FeastCount; }
	int32 Marriages() const { return MarriageCount; }
	/** (For the checks: a ruler's feast held now.) */
	bool HoldFeast(ESpaceFaction Host, FSpaceFactions& Factions);
	/** What someone at a place says of how things are there, from what the world knows of it: a siege, sickness, what is
	 *  short and what is plentiful, the works, the people's mood and why, who holds it and whether they took it, the
	 *  realm's wars and feasts, raiders about, the yard's slips; and, from one who trusts the player, the underground.
	 *  Each line with a glyph for it. */
	TArray<TPair<FString, FString>> TalkOf(int32 Place, const FSpaceFactions& Factions, bool bTrusted) const;
	/** The pirate clan that preys on a system: one with ships out there, or a haven of its own in it; None if none. */
	ESpaceFaction PirateClanIn(int32 Star) const;
	/** Goods the player has delivered for the world's work (relief, parts for the slips) go into the place's stores. */
	void SupplyDelivered(const FSpaceJobResult& Result, FSpaceEconomy& Economy);
	// --- fleet battles fought where the player is (the game fights them; these settle them in the world) ---
	/** Beaten in a battle the game fought: what is left of it makes for its home port, knocked about. */
	void RoutFleet(int32 FleetId);
	/** A ship taken in battle joins a fleet (the player's host), or a realm's laid-up reserve. */
	void ReinforceFleet(int32 FleetId, int32 Count, double Strength);
	void AddReserve(ESpaceFaction Of, double Strength);
	/** (For the checks: a host of a realm's raised at a place now, under one of its free lords.) */
	int32 SpawnHost(ESpaceFaction Of, int32 Place, int32 Count, FSpaceFactions& Factions);
	/** (For the checks: a fleet put at a place, out on station there.) */
	void PlaceFleet(int32 FleetId, int32 Place, bool bInPort = false);
	/** (For the checks: a fleet laying siege to a place at once, as if it had flown there.) */
	void SetBesieging(int32 FleetId, int32 Place);
	/** (For the checks: the work the world posts, posted now; and a place's stores of a good, wherever they are kept.) */
	void PostWorkNow(FSpaceEconomy& Economy, FSpaceFactions& Factions) { PostWork(Economy, Factions); }
	FSpaceStock* StoresOf(FSpaceEconomy& Economy, const int32 Place, const ESpaceGood Which) { return StockOf(Economy, Place, Which); }
	/** The game has put a fleet up as ships, or taken them down again. */
	void SetShown(int32 FleetId, int32 Ships);
	/** What a lord being held would cost to free, and the paying of it (from the player's purse); true if done. */
	bool PayRansom(int32 LordId, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	/** The player has given a lord something, or done them a turn: they think the better of the player. */
	void Befriend(int32 LordId, double By);
	/**
	 * The player as one of a realm's lords: sworn to whichever realm they have joined (None: to nobody), at their rank in it.
	 * Called as that changes. A sworn player is a candidate when the ruler gives out land, and is paid a share of what
	 * their places bring in.
	 */
	void SetPlayer(ESpaceFaction Realm, int32 Rank, FSpaceFactions& Factions);
	const FSpaceLord* PlayerLord() const { return Lord(PlayerId); }
	int32 PlayerRenown() const { return Renown; }
	/** What the player's places have paid them since last asked. */
	int32 TakePlayerIncome() { const int32 Out = Income; Income = 0; return Out; }
	/** The player's places now under siege, since last asked (for a warning). */
	TArray<int32> TakePlayerAlarms() { TArray<int32> Out = MoveTemp(Alarms); Alarms.Reset(); return Out; }
	/** Something done at a place that tells for or against a power there (a job, a ship lost): moves its influence in that system. */
	void Deed(int32 Place, ESpaceFaction Who, double Amount);
	static const TCHAR* StateName(ESpaceSystemState State);
	/** The player orders a pair of freighters of their own at the nearest yard, to work from a home port; false if they cannot pay or no yard will build. */
	bool BuyFreighters(int32 HomePlace, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	enum : int32 { FreighterPrice = 9000 };
	/** The player's own places: what they are taxed at, and the player's money spent on their walls and works. */
	bool IsPlayers(int32 Place) const { const FSpaceSettlement* Town = Settlement(Place); return Town && PlayerId > 0 && Town->Lord == PlayerId; }
	void SetTax(int32 Place, int32 Level);
	enum : int32 { FortifyPrice = 6000, EnlargePrice = 9000 };
	bool Fortify(int32 Place, FSpaceEconomy& Economy);
	bool Enlarge(int32 Place, ESpaceWorks Works, FSpaceEconomy& Economy);
	/** What a place pays its holder in a day, at its tax. */
	int32 HolderShare(const FSpaceSettlement& Town) const;
	/** Sells one of the player's freighter fleets off: half of what they cost, and whatever is in their purse. */
	int32 SellFreighters(int32 FleetId);
	/** The player's orders to a fleet of their own about a place: 0 as they please, 1 one of the places they keep to, 2 never go there. */
	int32 FreighterOrder(int32 FleetId, int32 Place) const;
	void SetFreighterOrder(int32 FleetId, int32 Place, int32 Order);
	/** The places the player's fleet could trade at, from its home port. */
	TArray<int32> FreighterReach(int32 FleetId) const;
	/** The player's name grows: a ship of the world's brought down, a job done. */
	void AddRenown(int32 By) { Renown += FMath::RoundToInt32(By * (1.0 + 0.05 * LeaderLevel)); if (FSpaceLord* Me = FindLord(PlayerId)) { Me->Renown = Renown; } }
	/** The player's skills that tell on the world: leadership (renown) and persuasion (ransoms). */
	void SetPlayerSkills(const int32 Leadership, const int32 Persuasion) { LeaderLevel = Leadership; PersuadeLevel = Persuasion; }
	/** What the player would pay to free a lord (persuasion talks it down). */
	int32 RansomFor(const FSpaceLord& Who) const { return FMath::RoundToInt32(Who.Ransom * (1.0 - 0.04 * PersuadeLevel)); }

	// --- for checks -----------------------------------------------------------------------

	/** A fleet an escort has been taken for waits in port for the escort; let go, it carries on as it would. */
	void HoldForEscort(int32 FleetId) { if (FSpaceFleet* Each = FindFleet(FleetId)) { Each->Wait = 1.0e7; } }
	void ReleaseEscort(int32 FleetId) { if (FSpaceFleet* Each = FindFleet(FleetId)) { Each->Wait = 0.0; Each->Shown = 0; } }
	/** A place falls to a realm now, as if stormed (for checks). */
	void ForceFall(int32 Place, ESpaceFaction Taker, FSpaceFactions& Factions) { Fall(Place, Taker, Factions); }
	/** Starts a war between two realms now, as if declared. */
	void ForceWar(ESpaceFaction A, ESpaceFaction B, FSpaceFactions& Factions);
	int32 TonnesSold() const { return Hauled; }
	int32 TonnesMined() const { return Dug; }
	int32 Sieges() const { return SiegeCount; }
	int32 PlacesTaken() const { return TakenCount; }

	TSharedRef<FJsonObject> Save() const;
	/** Reads the world back. With the factions given, outposts founded since the world began are put back too. */
	void Load(const TSharedPtr<FJsonObject>& From, FSpaceFactions* Factions = nullptr);

	// --- lords as people (SpaceLords.cpp) -------------------------------------------------------

	/** What a lord would have of the player, in words, or empty. */
	FString FavourText(const FSpaceLord& Who) const;
	/** The player's dealings with a lord. Each returns why not, or empty when done. */
	FString GiveGift(int32 LordId, int32 Credits, FSpaceEconomy& Economy);
	FString DoMoneyFavour(int32 LordId, FSpaceEconomy& Economy);
	/** Asks what they know of their realm's security: the player has eyes in their places for a week. */
	FString AskWhatTheyKnow(int32 LordId, FSpaceFactions& Factions);
	/** Asks the ruler of the player's realm for land of their own. */
	FString AskForLand(int32 LordId, FSpaceFactions& Factions);
	/** Asks a lord to bring themself and what they hold over to the player's movement (or to whatever the player leads). */
	FString WinOver(int32 LordId, FSpaceFactions& Factions);
	enum : int32 { LordKeys = 500000 };
	/** The player, a lord of a realm at war, raises a host of their own (from the realm's laid-up warships and its treasury), sends
	 * it against an enemy place, or stands it down. Each returns why not, or empty. */
	FString RaisePlayerHost(FSpaceFactions& Factions);
	FString SendPlayerHost(int32 Target, FSpaceFactions& Factions);
	FString StandDownPlayerHost();
	/** The player's host, if they have one out. */
	const FSpaceFleet* PlayerHost() const;
	/** A lord's goods favour done (see PostLordWork): they think the better of the player. */
	void LordWorkDone(const FSpaceJobResult& Result);
	/** The player brought down a ship of a realm's: its lords think the worse of them. */
	void ShipOfTheirs(ESpaceFaction Realm);
	/** The player did work for a realm: its lords think a little the better of them. */
	void DoneForRealm(ESpaceFaction Realm);

	// --- the player's company (SpaceCorporation.cpp) -------------------------------------------

	/** The player's company, once chartered: a power of its own (a corporation), its treasury its funds. */
	ESpaceFaction PlayerCorporation() const { return PlayerCorp; }
	const TArray<FSpaceHolding>& Holdings() const { return Owned; }
	const TArray<FSpaceProject>& Projects() const { return Building; }
	enum : int32 { CharterPrice = 10000 };
	/** Each returns why not, or empty when done. */
	FString Charter(const FString& Name, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	FString CompanyDeposit(int32 Credits, FSpaceEconomy& Economy);
	FString CompanyWithdraw(int32 Credits, FSpaceEconomy& Economy);
	/** Works of a kind built at a place (its labour paid from the company's funds, its materials drawn from the place's stock as they are there). */
	FString BuildWorks(int32 Place, ESpaceWorks Works, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	/** An outpost of the company's own by a field of a system (its materials bought at the system's biggest friendly place). */
	FString FoundOutpost(int32 Field, ESpaceTownKind Kind, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	/** What works of a kind cost to build: the labour in credits, and the tonnes of materials. */
	static int32 WorksPrice(ESpaceWorks Works);
	/** What a tonne of a works' output sells for at a place now, less what its inputs cost there (credits). */
	double WorksMargin(int32 Place, ESpaceWorks Works, FSpaceEconomy& Economy);
	/** Whether a place has a good day's worth of a works' inputs in stock (else it would stand idle). */
	bool WorksInputsThere(int32 Place, ESpaceWorks Works, FSpaceEconomy& Economy);
	enum : int32 { OutpostPrice = 15000 };
	/** Why the company may not build at a place, or empty. */
	FString MayBuildAt(int32 Place, const FSpaceFactions& Factions) const;
	/** What the company's own places and holdings made it the last day. */
	int32 CompanyYesterday() const { return CorpYesterday; }

	// --- the underground (SpaceUnderground.cpp) ------------------------------------------------

	/** The world's own clock, game seconds. */
	double Now() const { return Clock; }
	const TArray<FSpaceMovement>& Movements() const { return Fronts; }
	const FSpaceMovement* Movement(int32 Id) const { return Fronts.FindByPredicate([Id](const FSpaceMovement& Each) { return Each.Id == Id; }); }
	/** The movement whose banner a faction is, or null. */
	const FSpaceMovement* MovementOf(ESpaceFaction Banner) const;
	const TArray<FSpaceAgent>& Agents() const { return Secret; }
	/** How a place's people feel, said in a word or two. */
	static FString UnrestName(double Unrest);
	/** What the player can know of the underground at a place: everything where they have a contact, less elsewhere. */
	bool PlayerSees(int32 Place) const;
	/** The player's dealings with the underground. Each returns why not, or empty when done. */
	FString JoinMovement(int32 MovementId, FSpaceFactions& Factions);
	FString FoundMovement(int32 Place, const FString& Name, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	FString FundCells(int32 MovementId, int32 Place, int32 Credits, FSpaceEconomy& Economy);
	FString CallRising(int32 MovementId, int32 Place, FSpaceFactions& Factions);
	FString HireContact(int32 Place, FSpaceEconomy& Economy);
	/** Arms carried to a movement's people at a place (by the player's job): stored against the day. */
	void ArmsDelivered(int32 MovementId, int32 Place, int32 Tonnes, FSpaceFactions& Factions);
	/** The player helped a movement's people wreck something at a place; how hard it was looked into. */
	void SabotageDone(int32 MovementId, int32 Place, FSpaceFactions& Factions);
	/** A job of a movement's has ended (see PostMovementWork): what comes of it, and anything the player should be told. */
	FString MovementWorkDone(const FSpaceJobResult& Result, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	enum : int32 { MovementKeys = 400000 };
	/** The player's standing with a movement moves (a job done for it, or against it). */
	void MovementDeed(int32 MovementId, double By, FSpaceFactions& Factions);
	/** How far each power's security suspects the player of working for the underground (0 to 100); at 70 they are wanted by it. */
	double SuspicionOf(ESpaceFaction Power) const { return Power < ESpaceFaction::Count ? Suspicion[static_cast<int32>(Power)] : 0.0; }
	bool IsWantedBy(ESpaceFaction Power) const { return Power < ESpaceFaction::Count && (WantedBits & (1ull << static_cast<int32>(Power))) != 0; }
	/** What it would cost to have a place's security look the other way for a few days, and the paying of it. */
	int32 BribePrice(int32 Place) const;
	FString BribeSecurity(int32 Place, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	/**
	 * Landing at a port: its security may look in the hold. Arms (ordnance) are contraband at the ports of governments and
	 * their member worlds for anyone they do not trust (standing under 30): found, they are taken, the pilot fined, and
	 * suspected. The keener the watch, and the more they suspect the pilot already, the likelier a search. Returns what to
	 * tell the player, or empty.
	 */
	FString Customs(int32 Place, FSpaceEconomy& Economy, FSpaceFactions& Factions, bool bCameInDark = false);
	/** Whether a good is contraband for the player at a place. */
	bool IsContraband(int32 Place, ESpaceGood Good, const FSpaceFactions& Factions) const;
	/** Whether a good is contraband for the player in the eyes of a power (its patrols, its ports). */
	bool IsContrabandFor(ESpaceFaction Power, ESpaceGood Good, const FSpaceFactions& Factions) const;
	/**
	 * A patrol of a power stops the player out in the lanes and searches the hold: arms it holds contraband are taken,
	 * the pilot fined and suspected the more; a clean hold eases their suspicion a little. Returns what to tell the player.
	 */
	FString SearchedInSpace(ESpaceFaction Power, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	/** The player has paid what a power asked (a fine to its marshals): no longer wanted by it, and suspected less. */
	void Pardon(ESpaceFaction Power, FSpaceFactions& Factions);
	/** The player has given a power's people cause to suspect them (refused a search, offered a bribe they would not take). */
	void SuspectPlayer(ESpaceFaction Power, double By, const FString& Why, FSpaceFactions& Factions) { Suspect(Power, By, Why, Factions); }
	/** A movement the player is in looks for the security's informers among its own people. */
	FString RootOutInformers(int32 MovementId, FSpaceFactions& Factions);
	/** For checks: suspicion of the player by a power raised at once. */
	void ForceSuspicion(ESpaceFaction Power, double By, FSpaceFactions& Factions) { Suspect(Power, By, TEXT("for the check"), Factions); }
	/** For checks: a place's shortage of one good set at once, as a share of need. */
	void ForceShortage(int32 Place, ESpaceGood Good, double Share)
	{
		if (FSpaceSettlement* Town = TownAt(Place))
		{
			Town->Short[static_cast<int32>(Good)] = FMath::Clamp(Share, 0.0, 1.0);
		}
	}
	/** For checks: a place's mood and its underground set at once. */
	void ForceUnrest(int32 Place, double Unrest, double Cells, double Garrison = -1.0)
	{
		if (FSpaceSettlement* Town = TownAt(Place))
		{
			Town->Unrest = Unrest;
			Town->Cells = Cells;
			Town->Garrison = Garrison >= 0.0 ? Garrison : Town->Garrison;
		}
	}
	/** For checks: the underground's daily round, run now. */
	void RunUnderground(FSpaceEconomy& Economy, FSpaceFactions& Factions) { Underground(Economy, Factions); }
	int32 Risings() const { return RisingCount; }
	/** For checks: what befalls the places, a day of it now. */
	void RunEvents(FSpaceEconomy& Economy, FSpaceFactions& Factions) { Events(Economy, Factions); }
	int32 Outbreaks() const { return OutbreakCount; }
	int32 Arrests() const { return ArrestCount; }
	int32 Secessions() const { return SecessionCount; }

private:
	void Underground(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void PostMovementWork(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void TickProjects(double Hours, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void LordsDaily(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Events(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void PostLordWork(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void PayHoldings(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Rivals(FSpaceFactions& Factions);
	TSharedRef<FJsonObject> SaveCompany() const;
	void LoadCompany(const TSharedPtr<FJsonObject>& From, FSpaceFactions* Factions);
	struct FFounded
	{
		int32 Place = -1;
		int32 Star = -1;
		ESpaceTownKind Kind = ESpaceTownKind::Mining;
		FString Name;
		ESpaceFaction Owner = ESpaceFaction::None;
		double Population = 2.5;
		double Scale = 0.4;
	};
	ESpaceFaction PlayerCorp = ESpaceFaction::None;
	FString CorpName;
	FLinearColor CorpColour = FLinearColor(0.9f, 0.8f, 0.35f);
	TArray<FSpaceHolding> Owned;
	TArray<FSpaceProject> Building;
	TArray<FFounded> Founded;
	int32 NextHolding = 1;
	int32 NextProject = 1;
	int32 CorpYesterday = 0;
	double UnrestTarget(const FSpaceSettlement& Town, const FSpaceFactions& Factions) const;
	FSpaceMovement* FindMovement(int32 Id) { return Fronts.FindByPredicate([Id](const FSpaceMovement& Each) { return Each.Id == Id; }); }
	FSpaceMovement& Found(int32 Place, ESpaceFaction Against, FSpaceMovement::EKind Kind, const FString& Named, FSpaceFactions& Factions);
	void Rise(FSpaceMovement& Front, int32 Place, FSpaceFactions& Factions);
	void Secede(ESpaceFaction Member, FSpaceFactions& Factions);
	void Arrest(FSpaceSettlement& Town, FSpaceFactions& Factions);
	ESpaceFaction FreeSlot() const;
	double UndergroundPace(const FSpaceSettlement& Town) const;
	TSharedRef<FJsonObject> SaveUnderground() const;
	void LoadUnderground(const TSharedPtr<FJsonObject>& From);
	void Suspect(ESpaceFaction Power, double By, const FString& Why, FSpaceFactions& Factions);
	TArray<FSpaceMovement> Fronts;
	TArray<FSpaceAgent> Secret;
	double Suspicion[static_cast<int32>(ESpaceFaction::Count)] = {};
	uint64 WantedBits = 0;
	int32 NextMovement = 1;
	int32 NextAgent = 1;
	int32 RisingCount = 0;
	int32 ArrestCount = 0;
	int32 SecessionCount = 0;
	int32 OutbreakCount = 0;

private:
	// The working life, every game hour (or part of one).
	void Work(double Hours, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Regrow(double Hours);
	// Fleets.
	void TickFleet(FSpaceFleet& Each, double DeltaSeconds, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Arrive(FSpaceFleet& Each, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Decide(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void DecideTrade(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void DecideMine(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void DecidePatrol(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceFactions& Factions);
	void DecideRaid(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceFactions& Factions);
	void DecideHost(FSpaceFleet& Each, const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Send(FSpaceFleet& Each, int32 To, const FSpaceSystem& System);
	void SellAll(FSpaceFleet& Each, int32 Place, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	bool Welcome(const FSpaceFleet& Each, int32 Place, const FSpaceFactions& Factions) const;
	// Fights.
	void Meetings(const FSpaceSystem& System, FSpaceFactions& Factions);
	void Fight(TArray<FSpaceFleet*>& A, TArray<FSpaceFleet*>& B, int32 Place, int32 LaneTo, FSpaceFactions& Factions);
	void Sieges(double Hours, FSpaceFactions& Factions, FSpaceEconomy& Economy);
	void Fall(int32 Place, ESpaceFaction Taker, FSpaceFactions& Factions);
	// Lords and realms.
	void Politics(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Daily(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void RaiseHost(FSpaceLord& Who, int32 Place, FSpaceFactions& Factions);
	void Captured(FSpaceLord& Who, ESpaceFaction By, FSpaceFactions& Factions);
	void Grant(int32 Place, ESpaceFaction Realm, int32 Preferred, FSpaceFactions& Factions);
	void Defect(FSpaceLord& Who, ESpaceFaction To, FSpaceFactions& Factions);
	void Replace(ESpaceFaction Faction, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Invest(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	// Work for the player, made from what is going on in Helion.
	void PostWork(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	// Influence and states, every day.
	void Sway(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	double StatePace(int32 Star) const;
	// Ships: ordered at yards, built from components, handed over.
	bool Order(ESpaceFaction Buyer, FSpaceOrder::EClass Class, FSpaceFactions& Factions, FSpaceFleet::EKind Makes = FSpaceFleet::EKind::Hauler);
	/** How many jumps out a fleet looks for trade: Helion's own small haulers keep to Helion; free traders based there run to its
	 * neighbours; the galaxy's bulk freighters work two jumps out. */
	int32 Reach(const FSpaceFleet& Each) const;
	void BuildShips(double Hours, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Arm(FSpaceFactions& Factions);
	// The galaxy beyond Helion: made with the world.
	void MakeStars(const FSpaceSystem& System);
	void MakeGalaxy(const FSpaceSystem& System, FSpaceEconomy& Economy, FSpaceFactions& Factions);
	FSpaceField& AddField(int32 Star, const FString& Name, double Water, double Ore, double Lumenite);
	FSpaceSettlement& AddTown(int32 Star, ESpaceTownKind Kind, const FString& Name, ESpaceFaction Owner, FSpaceFactions& Factions);
	void AddLords(ESpaceFaction Realm, int32 Count);
	/** A good's stock at a place: one of the economy's markets in Helion, a settlement's own warehouses elsewhere. */
	FSpaceStock* StockOf(FSpaceEconomy& Economy, int32 Place, ESpaceGood Which);
	double PriceOf(FSpaceEconomy& Economy, int32 Place, ESpaceGood Which);
	/** Places a fleet here would trade with: its own system and those a jump or two away. */
	TArray<int32> Nearby(int32 Place, int32 MaxJumps) const;
public:
	bool IsPirate(ESpaceFaction Which) const { return Realm(Which).Kind == ESpacePolity::Pirates; }
	/** Whether two sides fight on sight. */
	bool Foes(const FSpaceFactions& Factions, ESpaceFaction A, ESpaceFaction B) const;
	/** Whether a realm declares wars and lays sieges (governments and states do; corporations, guilds and pirates do not). */
	bool MakesWar(ESpaceFaction Which) const;
private:
	FSpaceFleet& NewFleet(FSpaceFleet::EKind Kind, ESpaceFaction Faction, int32 Home, int32 Ships);
	FSpaceSettlement* TownAt(int32 Place);
	FString NameOf(int32 Place) const { const FString* Found = PlaceNames.Find(Place); return Found ? *Found : FString(TEXT("somewhere")); }
	FSpaceField* Drift(int32 Place);
	FSpaceFleet* FindFleet(int32 Id);
	FSpaceLord* FindLord(int32 Id);
	FSpaceRealm& RealmOf(ESpaceFaction Which) { return Which < ESpaceFaction::Count ? Realms[static_cast<int32>(Which)] : Nobody; }
	int32 Capital(ESpaceFaction Which, const FSpaceFactions& Factions) const;
	int32 NearestFriendly(ESpaceFaction Which, int32 From, const FSpaceSystem& System, const FSpaceFactions& Factions) const;
	TArray<int32> Ports() const;
	void Tell(const FString& Line, double Now, int32 Place, FSpaceFactions& Factions);
	uint32 Roll();
	double Chance() { return (Roll() % 10000) / 10000.0; }

	bool bBuilt = false;
	TArray<FSpaceSettlement> Towns;
	TArray<FSpaceField> Drifts;
	TArray<FSpaceFleet> Ships;
	TArray<FSpaceLord> Nobles;
	FSpaceRealm Realms[static_cast<int32>(ESpaceFaction::Count)];
	FSpaceRealm Nobody; // the independents: no realm, but somewhere for their takings to go
	TMap<int32, FString> PlaceNames;
	TArray<FSpaceStar> Galaxy;
	TArray<FSpaceSector> Regions;
	TArray<int32> JumpTable;     // star × star
	int32 Home = -1;
	planet::Vec3d JumpPointM{0.0, 0.0, 0.0}; // where Helion's traffic to and from other systems comes and goes
	int32 LocalStar = -1;
	TMap<int32, planet::Vec3d> LocalAt;   // the local system's places (of the galaxy), metres
	TMap<int32, planet::Vec3d> LaneGates; // by star: where the lane to it leaves the local system
	int32 NextPlace = FirstGalaxyPlace;
	TMap<int32, double> Lanes;   // lane key to how much blood has been spilt on it lately
	TMap<int32, int32> Promised; // place*16+good to tonnes on their way there
	TArray<FSpaceClash> Clashes;
	TArray<FSpaceOrder> Book;
	int32 NextOrder = 1;
	int32 Delivered = 0;
	int32 PlayerId = -1;
	TArray<FSpaceFeast> Feasts;
	TMap<int32, double> LastFeast;   // a realm's index to when it last held one
	TMap<int32, int32> Courted;      // a lord's id to how often the player has courted them
	int32 PlayerSpouse = -1;
	int32 PlayerPort = -1;
	int32 FeastCount = 0;
	int32 MarriageCount = 0;
	void HousesDaily(FSpaceEconomy& Economy, FSpaceFactions& Factions);
	void Marry(FSpaceLord& A, FSpaceLord& B, FSpaceFactions& Factions);
	TSharedRef<FJsonObject> SaveHouses() const;
	void LoadHouses(const TSharedPtr<FJsonObject>& From);
	int32 PlayerRank = 0;
	int32 LeaderLevel = 0;
	int32 PersuadeLevel = 0;
	int32 Renown = 0;
	int32 Income = 0;
	TArray<int32> Alarms;
	TArray<TMap<int32, double>> Deeds; // by star: power to what has been done for (+) or against (-) it there lately
	TSet<int32> AlarmsRaised;
	FString News;
	double Clock = 0.0;
	double WorkClock = 0.0;
	double ThinkClock = 0.0;
	double MeetClock = 0.0;
	int32 DayDone = 0;
	int32 NextFleet = 1;
	int32 NextLord = 1;
	uint32 Dice = 1;
	int32 Hauled = 0;
	int32 Dug = 0;
	int32 SiegeCount = 0;
	int32 TakenCount = 0;
};
