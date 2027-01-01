#include "SpaceDailyLife.h"
#include "SpaceBodySwing.h"
#include "SpaceBodyTalkPlay.h"
#include "SpaceCarryLife.h"
#include "SpaceQuarterPatrons.h"
#include "SpaceShip.h"
#include "EngineUtils.h"

#include "SpaceDailyRain.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceAnimInstance.h"
#include "SpaceDailyPose.h"
#include "SpaceDailyProps.h"
#include "SpaceDailySets.h"
#include "SpaceDailyStreet.h"
#include "SpaceDailySolve.h"
#include "SpaceDailyCapture.h"
#include "SpaceSite.h"
#include "SpaceTownsfolk.h"

namespace
{
	using namespace SpaceDaily;
	using EWhere = FSpaceDailyLife::EWhere;

	TArray<FSpaceDailyLife*>& Everybody() { static TArray<FSpaceDailyLife*> All; return All; }

	enum ETrade : uint8 { Anyone = 1, Worker = 2, Keeper = 4, Guard = 8, Townsfolk = Anyone|Keeper, All = 15 };

	uint8 TradeOf(const FString& Role)
	{
		if (Role == TEXT("guard") || Role == TEXT("gate_guard") || Role == TEXT("raider") || Role == TEXT("smuggler_lookout")) { return Guard; }
		if (Role == TEXT("mechanic") || Role == TEXT("engineer") || Role == TEXT("worker") || Role == TEXT("dock_master") || Role.Contains(TEXT("technician")) || Role.Contains(TEXT("loader"))) { return Worker; }
		if (Role == TEXT("merchant") || Role == TEXT("trader") || Role == TEXT("bartender") || Role == TEXT("barkeep") || Role == TEXT("barista")) { return Keeper; }
		return Anyone;
	}

	struct FOffer { EWhere Where; EAct Act; float Weight; uint8 Trades = All; };
	const FOffer Offers[] = {
		{EWhere::Watch, EAct::GunChest, 3.f}, {EWhere::Watch, EAct::GunChestLow, 2.f}, {EWhere::Watch, EAct::GunStacked, 1.6f}, {EWhere::Watch, EAct::GunDown, 2.2f},
		{EWhere::Watch, EAct::GunDownBelt, 1.4f}, {EWhere::Watch, EAct::GunShoulder, 1.8f}, {EWhere::Watch, EAct::GunCradle, 2.f},

		{EWhere::Walk, EAct::Pockets, 2.2f, Anyone|Worker}, {EWhere::Walk, EAct::PocketOne, 2.f}, {EWhere::Walk, EAct::PocketJacket, 1.6f, Townsfolk}, {EWhere::Walk, EAct::BehindBack, 1.3f, Townsfolk},
		{EWhere::Walk, EAct::ReadPad, 1.f}, {EWhere::Walk, EAct::CallEar, .8f}, {EWhere::Walk, EAct::EatRoll, .7f, Anyone|Worker}, {EWhere::Walk, EAct::CarryBag, 2.6f, Townsfolk}, {EWhere::Walk, EAct::CarryToolbox, 2.6f, Worker},
		{EWhere::Walk, EAct::CarryCup, 1.2f}, {EWhere::Walk, EAct::Strap, .7f, Anyone}, {EWhere::Walk, EAct::CheckList, .8f, Worker}, {EWhere::Walk, EAct::Crossed, .3f, Anyone}, {EWhere::Walk, EAct::None, 3.f},
		{EWhere::Walk, EAct::LookAround, 1.8f}, {EWhere::Walk, EAct::ThumbsBelt, .9f, Anyone|Worker}, {EWhere::Walk, EAct::HandsFront, .6f, Townsfolk}, {EWhere::Walk, EAct::WristCheck, 1.f}, {EWhere::Walk, EAct::BagsTwo, 1.6f, Townsfolk},
		{EWhere::Walk, EAct::TextPad, .7f}, {EWhere::Walk, EAct::WarmHands, .8f}, {EWhere::Walk, EAct::Yawn, .35f},
		{EWhere::Stand, EAct::TextPad, 1.1f}, {EWhere::Stand, EAct::WarmHands, 1.3f}, {EWhere::Stand, EAct::Yawn, .6f}, {EWhere::Stand, EAct::ScratchHead, .4f}, {EWhere::Stand, EAct::RollShoulder, .5f, Worker},
		{EWhere::Panel, EAct::ScratchHead, .5f, Worker}, {EWhere::Panel, EAct::WipeBrow, .5f, Worker}, {EWhere::Panel, EAct::DustHands, .4f, Worker}, {EWhere::Shop, EAct::ScratchHead, .5f}, {EWhere::Chat, EAct::PointWay, .5f},
		// (these with somebody at their side)
		{EWhere::Walk, EAct::TalkHands, 2.f}, {EWhere::Walk, EAct::TalkOne, 1.2f}, {EWhere::Walk, EAct::TalkPocket, 2.f},

		{EWhere::Stand, EAct::ShiftBag, 1.4f}, {EWhere::Stand, EAct::RestBag, 1.8f}, {EWhere::Stand, EAct::ShiftToolbox, 1.2f, Worker}, {EWhere::Stand, EAct::RestToolbox, 1.8f, Worker},
		{EWhere::Chat, EAct::ShiftBag, .4f}, {EWhere::Chat, EAct::RestBag, .5f}, {EWhere::Chat, EAct::RestToolbox, .5f, Worker},
		{EWhere::Stand, EAct::Pockets, 1.6f}, {EWhere::Stand, EAct::PocketOne, 1.6f}, {EWhere::Stand, EAct::PocketJacket, 1.1f, Townsfolk}, {EWhere::Stand, EAct::BehindBack, 1.3f}, {EWhere::Stand, EAct::Hips, 1.f},
		{EWhere::Stand, EAct::HipOne, 1.6f}, {EWhere::Stand, EAct::Crossed, 1.8f}, {EWhere::Stand, EAct::HoldElbow, .9f, Anyone}, {EWhere::Stand, EAct::ReadPad, 1.2f}, {EWhere::Stand, EAct::CallEar, .8f}, {EWhere::Stand, EAct::SipCup, 1.6f},
		{EWhere::Stand, EAct::SipFlask, .8f}, {EWhere::Stand, EAct::EatRoll, .7f}, {EWhere::Stand, EAct::Tidy, .8f}, {EWhere::Stand, EAct::Stretch, .6f}, {EWhere::Stand, EAct::Strap, .4f, Anyone},
		{EWhere::Stand, EAct::CheckList, 2.2f, Worker|Keeper}, {EWhere::Stand, EAct::CountCrates, 1.8f, Worker}, {EWhere::Stand, EAct::Sweep, 1.4f, Worker|Keeper}, {EWhere::Stand, EAct::BroomCarry, .15f, Worker|Keeper}, {EWhere::Chat, EAct::BroomCarry, .1f, Worker|Keeper}, {EWhere::Walk, EAct::BroomCarry, .5f, Worker|Keeper}, {EWhere::Stand, EAct::PadReport, .8f, Worker},
		{EWhere::Stand, EAct::LookAround, 1.2f}, {EWhere::Stand, EAct::ThumbsBelt, .9f, Anyone|Worker}, {EWhere::Stand, EAct::HandsFront, 1.f}, {EWhere::Stand, EAct::WristCheck, .9f}, {EWhere::Stand, EAct::BagFront, 1.4f, Townsfolk}, {EWhere::Stand, EAct::CarryBag, .6f, Townsfolk}, {EWhere::Stand, EAct::BagsTwo, .4f, Townsfolk}, {EWhere::Stand, EAct::CarryToolbox, .7f, Worker}, {EWhere::Stand, EAct::CarryCup, .5f},

		{EWhere::Shop, EAct::ShopPick, 5.f}, {EWhere::Shop, EAct::ShopLean, 2.f}, {EWhere::Shop, EAct::ShopThink, 1.8f}, {EWhere::Shop, EAct::ShopPoint, 1.2f}, {EWhere::Shop, EAct::ShopBag, 1.f}, {EWhere::Shop, EAct::PocketOne, .9f}, {EWhere::Shop, EAct::HipOne, .8f}, {EWhere::Shop, EAct::Crossed, .7f}, {EWhere::Shop, EAct::BagsTwo, .3f}, {EWhere::Shop, EAct::SipCup, .6f}, {EWhere::Shop, EAct::CarryToolbox, .3f},

		{EWhere::Panel, EAct::PanelDriver, 1.6f, Worker}, {EWhere::Panel, EAct::PanelWrench, 1.6f, Worker}, {EWhere::Panel, EAct::PanelPress, 1.3f, Worker}, {EWhere::Panel, EAct::PanelScan, 1.3f, Worker}, // (No welding with a bare hand before the eyes: PanelShield has a dark glass in it.)
		{EWhere::Panel, EAct::PanelLamp, 1.f, Worker}, {EWhere::Panel, EAct::PanelList, 1.2f, Worker}, {EWhere::Panel, EAct::PanelWipe, .9f, Worker}, {EWhere::Panel, EAct::PanelThink, .8f, Worker},

		{EWhere::Floor, EAct::FloorWrench, 1.5f}, {EWhere::Floor, EAct::FloorFit, 1.3f}, {EWhere::Floor, EAct::FloorWeld, 1.2f}, {EWhere::Floor, EAct::FloorScan, 1.f}, {EWhere::Floor, EAct::FloorPad, 1.f},
		{EWhere::Floor, EAct::FloorBrush, .8f}, {EWhere::Floor, EAct::FloorLamp, 1.f},

		{EWhere::Table, EAct::TableDrink, 1.4f}, {EWhere::Table, EAct::TableTea, 1.1f}, {EWhere::Table, EAct::TableGlass, .8f}, {EWhere::Table, EAct::TableFlask, 1.f}, {EWhere::Table, EAct::TableBowl, 2.2f}, {EWhere::Table, EAct::TablePlate, 2.f}, {EWhere::Table, EAct::TableRoll, 1.2f},
		{EWhere::Table, EAct::TablePad, 1.4f}, {EWhere::Table, EAct::TableTalkCup, 1.4f}, {EWhere::Table, EAct::TableElbows, .9f}, {EWhere::Table, EAct::TableWait, .8f},

		{EWhere::Bench, EAct::BenchRest, 1.8f}, {EWhere::Bench, EAct::BenchPad, 1.5f}, {EWhere::Bench, EAct::BenchFlask, 1.f}, {EWhere::Bench, EAct::BenchLean, 1.3f}, {EWhere::Bench, EAct::BenchBack, 1.3f}, {EWhere::Bench, EAct::BenchRoll, 1.f},

		{EWhere::Counter, EAct::BarLean, 1.8f}, {EWhere::Counter, EAct::BarDrink, 1.f}, {EWhere::Counter, EAct::BarMug, .7f}, {EWhere::Counter, EAct::BarTea, .6f}, {EWhere::Counter, EAct::BarWait, 1.5f}, {EWhere::Counter, EAct::BarPoint, 1.4f}, {EWhere::Counter, EAct::BarTalk, 1.1f},

		{EWhere::Staff, EAct::Wipe, 1.9f}, {EWhere::Staff, EAct::PolishGlass, 1.7f}, {EWhere::Staff, EAct::PourDrink, 1.7f}, {EWhere::Staff, EAct::Serve, 1.4f}, {EWhere::Staff, EAct::HandOver, 9.f}, {EWhere::Staff, EAct::Till, 1.4f}, {EWhere::Staff, EAct::Stock, 1.4f}, {EWhere::Staff, EAct::StaffLean, 1.f},

		{EWhere::Chat, EAct::TalkHands, 1.6f}, {EWhere::Chat, EAct::TalkOne, 1.5f}, {EWhere::Chat, EAct::TalkPocket, 1.5f}, {EWhere::Chat, EAct::TalkCrossed, 1.4f}, {EWhere::Chat, EAct::TalkHip, 1.1f}, {EWhere::Chat, EAct::TalkCup, 1.2f},
		// Before something worth seeing; at a shrine; beside a cart that is to be loaded.
		{EWhere::View, EAct::HoldElbow, 1.6f}, {EWhere::View, EAct::BehindBack, 2.f}, {EWhere::View, EAct::ShopThink, 1.2f}, {EWhere::View, EAct::LookAround, 1.6f}, {EWhere::View, EAct::Crossed, 1.2f}, {EWhere::View, EAct::Pockets, 1.f}, {EWhere::View, EAct::WatchSky, .7f}, {EWhere::View, EAct::BagFront, .7f, Townsfolk}, {EWhere::View, EAct::SipCup, .5f}, {EWhere::View, EAct::HipOne, .7f},
		{EWhere::Shrine, EAct::Pray, 3.f}, {EWhere::Shrine, EAct::HandsFront, 2.f}, {EWhere::Shrine, EAct::HandOnHeart, .9f}, {EWhere::Shrine, EAct::BehindBack, .4f},
		{EWhere::Cart, EAct::CheckList, 2.2f}, {EWhere::Cart, EAct::CountCrates, 2.f}, {EWhere::Cart, EAct::PadReport, 1.2f}, {EWhere::Cart, EAct::WipeBrow, 1.f}, {EWhere::Cart, EAct::RollShoulder, .9f}, {EWhere::Cart, EAct::Hips, 1.f}, {EWhere::Cart, EAct::ThumbsBelt, .9f}, {EWhere::Cart, EAct::SipFlask, .9f}, {EWhere::Cart, EAct::CallEar, .6f}, {EWhere::Cart, EAct::Stretch, .8f}, {EWhere::Cart, EAct::DustHands, .8f}, {EWhere::Cart, EAct::ScratchHead, .5f},
		// Trades. (Who does which at what hour: HourShare.)
		{EWhere::Panel, EAct::PanelGrind, 1.3f, Worker}, {EWhere::Panel, EAct::PanelShield, 1.9f, Worker}, {EWhere::Panel, EAct::PanelHeave, 1.3f, Worker}, {EWhere::Panel, EAct::PanelPaint, 1.2f, Worker}, {EWhere::Panel, EAct::PanelBuff, .9f, Worker}, {EWhere::Panel, EAct::StretchTwist, .4f, Worker},
		{EWhere::Stand, EAct::HoseCoil, 1.1f, Worker}, {EWhere::Stand, EAct::Mop, 1.3f, Worker|Keeper}, {EWhere::Walk, EAct::TallyWalk, 1.2f, Worker|Keeper}, {EWhere::Stand, EAct::TallyWalk, 1.f, Worker|Keeper}, {EWhere::Cart, EAct::TallyWalk, 1.4f}, {EWhere::Cart, EAct::StretchTwist, .8f},
		{EWhere::Staff, EAct::CookPan, 1.3f}, {EWhere::Staff, EAct::Chop, 1.3f}, {EWhere::Staff, EAct::PolishRow, 1.3f}, {EWhere::Staff, EAct::ShelfSort, 1.4f},
		{EWhere::Stand, EAct::StretchUp, .5f}, {EWhere::Stand, EAct::StretchTwist, .5f}, {EWhere::Stand, EAct::EatBox, .8f}, {EWhere::Walk, EAct::EatBox, .7f, Anyone|Worker}, {EWhere::Bench, EAct::BenchEdge, 1.4f},
		// Somewhere to rest that is not a seat.
		{EWhere::Rail, EAct::RailLean, 3.f}, {EWhere::Rail, EAct::RailElbow, 2.2f},
		{EWhere::Wall, EAct::WallFoot, 3.f}, {EWhere::Wall, EAct::WallArms, 2.4f}, {EWhere::Wall, EAct::ReadPad, .7f}, {EWhere::Wall, EAct::EatRoll, .5f}, {EWhere::Wall, EAct::CallEar, .4f},
		{EWhere::Heels, EAct::SquatHeels, 3.f}, {EWhere::Heels, EAct::SquatPad, 1.4f},
		{EWhere::Ledge, EAct::LedgeEdge, 2.2f}, {EWhere::Ledge, EAct::LedgeKnees, 2.f}, {EWhere::Ledge, EAct::LedgeArms, 1.4f}, {EWhere::Ledge, EAct::LedgeRoll, 1.2f}, {EWhere::Ledge, EAct::LedgePad, 1.4f},
		{EWhere::Floor, EAct::KneelFriend, 60.f}, {EWhere::Chat, EAct::ArgueJab, 40.f}, {EWhere::Chat, EAct::ArguePalms, 40.f},
		// (only out in the rain)
		{EWhere::Walk, EAct::RainCollar, 3.f}, {EWhere::Walk, EAct::RainArm, 2.2f}, {EWhere::Walk, EAct::RainHug, 2.4f},
		{EWhere::Stand, EAct::RainCollar, 1.6f}, {EWhere::Stand, EAct::RainHug, 3.f}, {EWhere::Stand, EAct::RainPalm, 2.2f},
		{EWhere::Chat, EAct::RainHug, 1.6f}, {EWhere::Chat, EAct::RainCollar, .8f},

		{EWhere::Chat, EAct::BagFront, .5f}, {EWhere::Chat, EAct::CarryBag, .4f}, {EWhere::Chat, EAct::BagsTwo, .3f}, {EWhere::Chat, EAct::CarryToolbox, .4f},
	};

	/** What belongs to an hour: floors are washed when the people have gone, and nobody paints a hull by night. */
	double HourShare(const EAct Act, const double Hour)
	{
		const auto Between = [Hour](const double From, const double To) { return FMath::SmoothStep(From-.6, From+.6, Hour)*(1.-FMath::SmoothStep(To-.6, To+.6, Hour)); };
		switch (Act)
		{
		case EAct::Mop: return .35+2.2*FMath::Max(1.-FMath::SmoothStep(6., 8., Hour), FMath::SmoothStep(20., 22., Hour));
		case EAct::ShelfSort: return .5+1.6*Between(6., 10.);
		case EAct::CookPan: case EAct::Chop: return .4+1.4*FMath::Max3(Between(7., 9.), Between(11., 14.5), Between(17.5, 22.));
		case EAct::PolishRow: return .5+1.2*FMath::Max(Between(15., 18.), FMath::SmoothStep(21., 23., Hour));
		case EAct::EatBox: case EAct::LedgeRoll: return .3+1.6*FMath::Max(Between(11.5, 14.), Between(18., 21.));
		case EAct::PanelPaint: case EAct::PanelGrind: case EAct::HoseCoil: return .15+Between(7.5, 19.);
		case EAct::StretchUp: case EAct::StretchTwist: return .5+1.3*FMath::Max(Between(6., 8.5), Between(17., 20.));
		default: return 1.;
		}
	}

	/** Only for somebody the two of them are to do it with, and only while they are. */
	bool OfTwo(const EAct Act) { return Act >= EAct::Clasp && Act <= EAct::LaughBack; }
	bool OnLedge(const EAct Act) { return Act >= EAct::LedgeEdge && Act <= EAct::LedgePad; }

	/** How the body is at such a place: more than one where either will do (at a wall one leans, or just stands). */
	uint8 PostureAt(const EWhere At, const bool bWalking)
	{
		if (bWalking) { return Walking; }
		switch (At)
		{
		case EWhere::Table: case EWhere::Bench: return Seated;
		case EWhere::Floor: return Kneeling;
		case EWhere::Heels: return Squatting;
		case EWhere::Ledge: return Perched;
		case EWhere::Rail: case EWhere::Wall: case EWhere::View: return SpaceDaily::Standing|Leaning;
		default: return SpaceDaily::Standing;
		}
	}

	bool OldPostures() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorPosture")); return bPrior; }
	/** Got up with the house's mug: it is in the hand until nobody looks. */
	bool StillHeld(const EAct Act) { return Act >= EAct::HoldMug && Act <= EAct::HoldTea; }

	/** Whether an act is made for a body like that. */
	bool Suits(const FAct& Plan, const uint8 Posture)
	{
		// (Seven of the acts at a table used to pass for standing ones, and whatever is done at a rail, a wall, or down on the heels.)
		uint8 Made = Plan.Postures;
		if (OldPostures())
		{
			const EAct Is = Plan.Id;
			if ((Made&(Leaning|Squatting|Perched)) || Is == EAct::TableDrink || Is == EAct::TableFlask || Is == EAct::TableRoll || Is == EAct::TablePad || Is == EAct::TableTalkCup || Is == EAct::TableTea || Is == EAct::TableGlass) { Made |= SpaceDaily::Standing; }
		}
		// (Nobody strides along with a hand on the hip.)
		static const bool bPriorHipWalk = FParse::Param(FCommandLine::Get(), TEXT("PriorHipWalk"));
		if (Plan.Id == EAct::TalkOne && !bPriorHipWalk) { Made &= ~Walking; }
		return (Made&Posture) != 0;
	}

	bool Pocketed(const FAct& Plan, const bool bRight)
	{
		for (int I = 0; I < Plan.Count; ++I) { if (Plan.Steps[I].Event&(bRight ? GetR : GetL)) { return true; } }
		return false;
	}

	/** Whether it begins with something in sight that nobody has seen them bring. */
	bool Conjures(const FAct& Plan)
	{
		return (Plan.R != EItem::None && Plan.R != EItem::Gun && !Pocketed(Plan, true)) || (Plan.L != EItem::None && !Pocketed(Plan, false)) || Plan.Second != EItem::None;
	}

	/** Small enough to have been in a pocket or on a belt. */
	bool Small(const EItem Item)
	{
		return Item == EItem::None || Item == EItem::Pad || Item == EItem::Flask || Item == EItem::Roll || Item == EItem::Stylus || Item == EItem::Driver || Item == EItem::Lamp || Item == EItem::Cloth
			|| Item == EItem::Wrench || Item == EItem::Scanner || Item == EItem::Sticks || Item == EItem::Fork || Item == EItem::Grinder || Item == EItem::Roller || Item == EItem::Hose || Item == EItem::Shield || Item == EItem::Takeout;
	}

	/** Too big to be gone all at once: carried on into whatever they do next, or set down. */
	bool Bulky(const EItem Item) { return Item == EItem::Bag || Item == EItem::Toolbox || Item == EItem::Crate || Item == EItem::Coffee || Item == EItem::Broom || Item == EItem::Mop; }
	bool StandsOnFloor(const EItem Item) { return Item == EItem::Bag || Item == EItem::Toolbox || Item == EItem::Crate; }
	/** The house's, not theirs: it stays on the table or behind the counter. */
	bool OfTheHouse(const EItem Item)
	{
		return Item == EItem::Glass || Item == EItem::Mug || Item == EItem::Tea || Item == EItem::Bowl || Item == EItem::Plate || Item == EItem::Bottle || Item == EItem::Fork || Item == EItem::Pan || Item == EItem::Knife || Item == EItem::Spatula || Item == EItem::Pack;
	}
	bool Flat(const EItem Item) { return Item == EItem::Knife || Item == EItem::Spatula; }
	/** How a thing is when it is let go of: upright on its foot, or on its side with the handle towards them. Front: where its own front looked. */
	FQuat Resting(const EItem Item, const FVector& Up, const FVector& Front, const FVector& Ahead)
	{
		return Flat(Item) ? FRotationMatrix::MakeFromYZ(Up, (Ahead+.25*FVector::CrossProduct(Up, Ahead)).GetSafeNormal()).ToQuat() : FRotationMatrix::MakeFromZX(Up, Front).ToQuat();
	}

	bool OnTheFloor(const EAct Act) { return Act == EAct::RestBag || Act == EAct::RestToolbox; }
	uint32 Taste_(const ASpaceNpc& Who, const EAct Act) { return HashCombineFast(Who.GaitSeed(), static_cast<uint32>(Act)*2654435761u); }
	/** What is over as soon as it is done. Everything else is a way to stand. */
	const TArray<EAct>& OnceOnly()
	{
		static const TArray<EAct> Those = FParse::Param(FCommandLine::Get(), TEXT("PriorOnceOnly")) ? TArray<EAct>() : TArray<EAct>{EAct::ShiftBag, EAct::ShiftToolbox, EAct::RestBag, EAct::RestToolbox, EAct::WristCheck,
			EAct::ScratchHead, EAct::Stretch, EAct::StretchUp, EAct::StretchTwist, EAct::RollShoulder, EAct::WipeBrow, EAct::Yawn};
		return Those;
	}
	/** Whoever waits with a bag or a box mostly has it hanging there. Once in a long while it goes to the other hand, or down beside the foot for a time. -PriorBagWaits. */
	bool CalmBags() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorBagWaits")); return !bPrior; }
	/** Off until filmed (-BagStaysDown): the same at a shop front or a view. There it was down and up again every three seconds, for a minute and a half. */
	bool BagsAnywhere() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("BagStaysDown")); return bOn; }
	bool WithBag(const EAct Act) { return Act == EAct::ShiftBag || Act == EAct::ShiftToolbox || Act == EAct::RestBag || Act == EAct::RestToolbox; }
	double BagFor(const EAct Act, const double Roll, const double Else)
	{
		if (!CalmBags()) { return Else; }
		if (Act == EAct::ShiftBag || Act == EAct::ShiftToolbox) { return 7.5; } // (there is one change of hands in that, and no second)
		if (Act == EAct::RestBag || Act == EAct::RestToolbox) { return 90.; }   // (over once it has been taken up again)
		return Act == EAct::CarryBag || Act == EAct::CarryToolbox || Act == EAct::BagFront || Act == EAct::BagsTwo ? 40.+50.*Roll : Else;
	}
	EAct CarryOf(const EItem Item) { return Item == EItem::Toolbox ? EAct::CarryToolbox : EAct::CarryBag; }
	EAct RestOf(const EItem Item) { return Item == EItem::Toolbox ? EAct::RestToolbox : EAct::RestBag; }
	bool HasBulky(const FShown& Now) { return Bulky(Now.Item[0]) || Bulky(Now.Item[1]); }

	bool InTalk(const EAct Act) { return Act == EAct::TalkHands || Act == EAct::TalkOne || Act == EAct::TalkPocket || Act == EAct::TalkCrossed || Act == EAct::TalkHip || Act == EAct::TalkCup; }
	/** Nobody reads or takes a call with a friend at their side. */
	bool Alone(const EAct Act) { return Act == EAct::ReadPad || Act == EAct::CallEar || Act == EAct::CheckList || Act == EAct::TablePad || Act == EAct::PadReport || Act == EAct::WristCheck || Act == EAct::TextPad || Act == EAct::Yawn || Act == EAct::TallyWalk || Act == EAct::StretchUp || Act == EAct::EatBox; }

	bool OfRain(const EAct Act) { return Act >= EAct::RainCollar && Act <= EAct::RainPalm; }
	/** What nobody does with the rain coming down on it. */
	bool OfFairWeather(const EAct Act) { return Act == EAct::ReadPad || Act == EAct::TextPad || Act == EAct::PointWay || Act == EAct::EatRoll || Act == EAct::CheckList || Act == EAct::LookAround || Act == EAct::SipCup || Act == EAct::CarryCup || Act == EAct::Stretch || Act == EAct::BehindBack; }

	/** With things of its own ways of coming and going. */
	bool OwnWays(const FAct& Plan)
	{
		for (int I = 0; I < Plan.Count; ++I) { if (Plan.Steps[I].Event&(GetR|GetL)) { return true; } }
		return Plan.R == EItem::None && Plan.L == EItem::None;
	}

	bool NeedsWork(const FAct& Plan)
	{
		for (int I = 0; I < Plan.Count; ++I)
		{
			for (const FHand* H : {&Plan.Steps[I].L, &Plan.Steps[I].R}) { if (H->In == EFrame::Work || H->In == EFrame::Rest || H->In == EFrame::Second) { return true; } }
		}
		return false;
	}
}

const TArray<FSpaceDailyLife*>& FSpaceDailyLife::All() { return Everybody(); }

void FSpaceDailyLife::Frightened(ASpaceNpc& Who)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFright"));
	if (!bPrior && Who.Daily) { Who.Daily->FrightFrame = GFrameCounter; }
}

FSpaceDailyLife::FSpaceDailyLife() : Out(MakeShared<FSpaceDailyPose>()) { Everybody().Add(this); }

FSpaceDailyLife::~FSpaceDailyLife()
{
	Everybody().RemoveSwap(this);
	for (TArray<FThing>* List : {&Things, &Left}) { for (FThing& Each_ : *List) { if (USceneComponent* Part = Each_.Part.Get()) { SpaceDailyProps::Remove(Part); } } }
}

double FSpaceDailyLife::Roll()
{
	Dice = Dice*747796405u+2891336453u;
	return ((Dice >> 8)&0xffffffu)/double(0x1000000);
}

const FSpaceDailyLife* FSpaceDailyLife::Of(const ASpaceNpc& Who) { return Who.Daily.Get(); }

const USceneComponent* FSpaceDailyLife::Thing(const int32 Hand) const
{
	for (const FThing& One : Things) { if (One.At == Hand) { return One.Part.Get(); } }
	return nullptr;
}

TArray<TPair<EItem, const USceneComponent*>> FSpaceDailyLife::SetOut() const
{
	TArray<TPair<EItem, const USceneComponent*>> Found;
	for (const TArray<FThing>* List : {&Things, &Left}) { for (const FThing& One : *List) { if (One.At >= 2 && One.Part.IsValid() && One.Since >= One.Slides) { Found.Emplace(One.Item, One.Part.Get()); } } }
	return Found;
}

void FSpaceDailyLife::Script(ASpaceNpc& Who, const TArray<EAct>& Acts, const double InEach, const TOptional<FTransform>& Work)
{
	if (!Who.Daily) { Who.Daily = MakeShared<FSpaceDailyLife>(); }
	FSpaceDailyLife& Life = *Who.Daily;
	Life.Orders = Acts; Life.Each = InEach; Life.Order = 0; Life.bOrders = true;
	if (Work.IsSet())
	{
		Life.Base = Who.Site ? Who.Site->GetRootComponent() : nullptr;
		Life.WorkLocal = Life.Base.IsValid() ? Work->GetRelativeTransform(Life.Base->GetComponentTransform()) : Work.GetValue();
		Life.bWork = true;
	}
}

void FSpaceDailyLife::Duty(ASpaceNpc& Who, const EAct InMoving, TArray<TPair<EAct, double>>&& There, const TOptional<FTransform>& Work)
{
	if (!Who.Daily) { Who.Daily = MakeShared<FSpaceDailyLife>(); }
	FSpaceDailyLife& Life = *Who.Daily;
	Life.bDuty = !There.IsEmpty() || InMoving != EAct::None;
	Life.Moving = InMoving; Life.Stops = MoveTemp(There); Life.Stop = -1; Life.StopFor = 0.;
	Life.bWork = false;
	if (Work.IsSet())
	{
		Life.Base = Who.Site ? Who.Site->GetRootComponent() : nullptr;
		Life.WorkLocal = Life.Base.IsValid() ? Work->GetRelativeTransform(Life.Base->GetComponentTransform()) : Work.GetValue();
		Life.bWork = true;
	}
}

bool FSpaceDailyLife::LayOut(ASpaceNpc& Who, const EAct Take, const FTransform& Work)
{
	USceneComponent* Ground = Who.Site ? Who.Site->GetRootComponent() : nullptr;
	const FAct& Plan = ActOf(Take);
	if (!Who.Daily || !Ground || Who.Daily->LaidOut() || !SpaceDailyProps::Ready(Plan.R) || !SpaceDailyProps::Ready(Plan.L)) { return false; }
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const EItem Item = Side ? Plan.R : Plan.L;
		if (Item == EItem::None || !(Side ? Plan.RestR : Plan.RestL)) { continue; }
		const FVec& P = Side ? Plan.PlaceR : Plan.PlaceL;
		FThing Thing;
		Thing.Item = Item; Thing.At = 9; Thing.Side = Side; Thing.Since = 1.; Thing.bLaid = true; Thing.Home = P;
		Thing.Part = SpaceDailyProps::Make(Item, Who, Who.AppearanceSeed+static_cast<uint32>(Item)*31u+static_cast<uint32>(Side)*5u);
		USceneComponent* Part = Thing.Part.Get();
		if (!Part) { continue; }
		Part->AttachToComponent(Ground, FAttachmentTransformRules::KeepWorldTransform);
		Part->SetWorldLocationAndRotation(Work.TransformPosition(FVector(P.Y, P.X, P.Z)), Resting(Item, Work.GetUnitAxis(EAxis::Z), Work.GetUnitAxis(EAxis::Y), Work.GetUnitAxis(EAxis::X)));
		if (Item == EItem::Tray) { SpaceDailyProps::Load(Part, true, true); }
		Who.Daily->Left.Add(Thing);
	}
	return true;
}

bool FSpaceDailyLife::ShipOver(const ASpaceNpc& Who, FVector& Where)
{
	// (One look round for everybody, now and then.)
	static TArray<TWeakObjectPtr<ASpaceShip>> Ships;
	static double At = -1.;
	UWorld* World = Who.GetWorld();
	if (!World) { return false; }
	const double Now = World->GetTimeSeconds();
	if (Now < At || Now > At+3.) { At = Now; Ships.Reset(); for (TActorIterator<ASpaceShip> It(World); It; ++It) { Ships.Add(*It); } }
	double Best = FMath::Square(52000.);
	for (const auto& Each : Ships)
	{
		const ASpaceShip* Ship = Each.Get();
		if (!Ship || Ship->IsHidden() || Ship->SpeedMps() < 4.) { continue; }
		if (const double Off = FVector::DistSquared(Ship->GetActorLocation(), Who.GetActorLocation()); Off < Best) { Best = Off; Where = Ship->GetActorLocation(); }
	}
	return Best < FMath::Square(52000.);
}

void FSpaceDailyLife::Once(const EAct Act, const double Seconds)
{
	const FAct& Plan = ActOf(Act);
	if (!Suits(Plan, PostureAt(Place, false))) { return; }
	// (Not with something in the hands that would be gone.)
	for (const EItem Item : Out->Shown.Item) { if (Item != EItem::None) { return; } }
	if (!SpaceDailyProps::Ready(Plan.R) || !SpaceDailyProps::Ready(Plan.L)) { return; }
	Routine.Begin(Act, Dice += 13u);
	For = Seconds;
}

bool FSpaceDailyLife::Follow(const FTake* Clip)
{
	if (!Clip || !Clip->Has || !FreeHands()) { return false; }
	Routine.Begin(Clip->Act, Dice += 13u, false, false, 1);
	Routine.Follow(Clip);
	For = Clip->Length;
	return true;
}

bool FSpaceDailyLife::FreeHands() const
{
	const FShown& Now = Routine.Now();
	return !bOrders && !bDuty && !Fetching && (!Errand || Errand->Waits()) && Expects <= 0. && !Routine.Stopping() && Now.Item[0] == EItem::None && Now.Item[1] == EItem::None && Now.Placed[0] == EItem::None && Now.Placed[1] == EItem::None;
}

FSpaceDailyLife::ETalk FSpaceDailyLife::TalkOf(const ASpaceNpc& Who)
{
	const FSpaceDailyLife* Life = Who.Daily.Get();
	if (!Life || Who.Mood != ASpaceNpc::EMood::Calm || Who.IsOutOfIt()) { return ETalk::None; }
	const USkeletalMeshComponent* Legs = Who.BodyMesh();
	const USpaceAnimInstance* Pose = Legs ? Cast<USpaceAnimInstance>(Legs->GetAnimInstance()) : nullptr;
	const bool bTogether = Life->bInCompany && !Life->bAtShop && !Life->bResting;
	// (The groups in the street keep their turns to themselves, the bridge knows only of the others.)
	if ((Pose && Pose->Bridge.bIsSpeaking) || (bTogether && Life->bSaying)) { return ETalk::Speaks; }
	return bTogether || Who.bInDialogue || Who.ChatWith.IsValid() || Who.StreetPeer.IsValid() || Who.OnNeighbourWalk() ? ETalk::Listens : ETalk::None;
}

bool FSpaceDailyLife::FreeForTalk(const ASpaceNpc& Who)
{
	const FSpaceDailyLife* Life = Who.Daily.Get();
	return Life && Life->Routine.Idle() && Life->FreeHands() && !Life->Laden() && Who.Sitting < .05 && TalkOf(Who) != ETalk::None;
}

double FSpaceDailyLife::Mirth(const AActor* Whose)
{
	const ASpaceNpc* Who = Cast<ASpaceNpc>(Whose);
	if (!Who || !Who->Daily || Who->Mood != ASpaceNpc::EMood::Calm) { return 0.; }
	const SpaceDaily::FRoutine& Plan = Who->Daily->Routine;
	if (Plan.Act() != EAct::LaughBelly && Plan.Act() != EAct::LaughBack) { return 0.; }
	// (It is in the face before the hands are there, and dies away over the last of it.)
	return Plan.StepIndex() < 3 && !Plan.Stopping() ? 1. : .45;
}

bool FSpaceDailyLife::Tense() const
{
	const EAct Is = Routine.Act();
	return Wary > 0. || bCross || Is == EAct::BackOff || Is == EAct::BackOffOne || Is == EAct::ArgueJab || Is == EAct::ArguePalms;
}

bool FSpaceDailyLife::With(const EAct Act, const double Seconds, const FTransform& Work, const bool bFetch)
{
	const FAct& Plan = ActOf(Act);
	const ASpaceNpc* Who = Self.Get();
	if (!Who || !FreeHands() || !Suits(Plan, PostureAt(Place, false)) || !SpaceDailyProps::Ready(Plan.R) || !SpaceDailyProps::Ready(Plan.L)) { return false; }
	Base = Who->Site ? Who->Site->GetRootComponent() : nullptr;
	WorkLocal = Base.IsValid() ? Work.GetRelativeTransform(Base->GetComponentTransform()) : Work;
	bWork = true; SurveyedAs = EWhere::None;
	Routine.Begin(Act, Dice += 13u, false, bFetch);
	For = Seconds; Wait = .5+2.*Roll();
	bWasTalking = true; // (they are with somebody already: what they do together was cut short as if the other had only just come)
	return true;
}

void FSpaceDailyLife::PointOut(const ASpaceNpc& Asked, const FVector& Where)
{
	if (Asked.Daily) { Asked.Daily->ShowWayTo(Where); }
}

void FSpaceDailyLife::ShowWayTo(const FVector& Where)
{
	const ASpaceNpc* Who = Self.Get();
	if (!Who || !FreeHands() || Who->Sitting > .02 || Who->Crouch > .02) { return; }
	// (With the arm on that side: Side is which way round the act goes.)
	const FVector To = Who->GetActorTransform().InverseTransformVectorNoScale(Where-Who->GetActorLocation());
	Routine.Begin(EAct::PointWay, Dice += 13u, false, false, To.Y < 0. ? 0 : 1);
	Yonder = Where; Swing = 0.; For = 7.; Telling = 7.5;
}

void FSpaceDailyLife::GiveTo(FSpaceDailyLife& Other)
{
	const EItem Item = ActOf(Routine.Act()).R;
	const int32 Index = Things.IndexOfByPredicate([Item](const FThing& T) { return T.Item == Item && T.At < 2; });
	if (Index != INDEX_NONE) { FThing Thing = Things[Index]; Things.RemoveAtSwap(Index); Thing.Side = Other.Routine.Now().Mirrored ? 0 : 1; Other.Things.Insert(Thing, 0); }
	Routine.Give(false); Other.Routine.Give(true);
}

void FSpaceDailyLife::RestAt(const EWhere As, const TOptional<FTransform>& Work, const double High)
{
	RestAs = As;
	// (A hip joint is a hand above what it sits on.)
	Low = FMath::Clamp((92.-High-10.)/42., .12, 1.05);
	if (As == EWhere::None) { For = FMath::Min(For, 0.); return; }
	SurveyedAs = EWhere::None; bWork = Work.IsSet(); Wait = .1;
	if (const ASpaceNpc* Who = Self.Get(); Who && Work.IsSet())
	{
		Base = Who->Site ? Who->Site->GetRootComponent() : nullptr;
		WorkLocal = Base.IsValid() ? Work->GetRelativeTransform(Base->GetComponentTransform()) : Work.GetValue();
	}
}

/** On a round one act runs into the next without letting go of what is carried. */
bool FSpaceDailyLife::Serve(ASpaceNpc& Who, const double Dt)
{
	EAct Wanted = Moving;
	if (Who.bThere && !Stops.IsEmpty())
	{
		if (Stop < 0) { Stop = 0; StopFor = 0.; }
		else if ((StopFor += Dt) > Stops[Stop].Value && Stop+1 < Stops.Num()) { ++Stop; StopFor = 0.; }
		Wanted = Stops[Stop].Key;
	}
	else if (Stop >= 0) { Stop = -1; }
	if (Wanted == Routine.Act()) { return false; }
	if (Wanted == EAct::None) { return true; }
	// (Nothing is set down or taken up before they stand right for it. Where that will not come about, they go round to another side of the table.)
	if (Stop == 0 && Who.bThere && !InPlace(Who, Place == EWhere::Walk ? EWhere::Stand : Place, Dt))
	{
		// (Coming round does not count as time spent there.)
		StopFor = 0.; Who.ErrandFor += Dt;
		// (Metres from where they were sent, they are not turning to the table, they are stuck. Until a film has shown it better: -WaiterTries.)
		static const bool bTries = FParse::Param(FCommandLine::Get(), TEXT("WaiterTries"));
		if (bTries && FVector::DistSquared(Who.FloorAt, Who.ErrandAt) > 130.*130.)
		{
			if ((CaughtFor += Dt) > 1.) { CaughtFor = 0.; Turned = 0.; }
		}
		else { CaughtFor = 0.; }
		if (Turned <= 0. && Who.Site && Who.Site->Patrons()) { Who.Site->Patrons()->AnotherSide(Who); }
		return false;
	}
	const FAct& Plan = ActOf(Wanted);
	if (SpaceDailyProps::Ready(Plan.R) && SpaceDailyProps::Ready(Plan.L)) { Routine.Begin(Wanted, Dice += 7u); }
	return false;
}

EWhere FSpaceDailyLife::Where(const ASpaceNpc& Who, const double Speed) const
{
	if (Who.Berth || Who.OnDayTrip() || Who.IsStreetcarDriver() || Who.IsOutOfIt() || Who.InOtherSeat() || Speed > 215.) { return EWhere::None; }
	// (A pistol has carries of its own.)
	if (Who.bGunShown) { return Who.GunBite > 0. && Who.GunReach < 9000. ? EWhere::None : EWhere::Watch; }
	if (Who.IsArrivedAtSmartSlot())
	{
		const FSpaceSmartObjectClaim& Claim = Who.GetActiveSmartClaim();
		if (Claim.bHasSeatHip) { return Who.Sitting > .98 && (!Who.BenchVisit || Who.BenchVisit->Seated()) ? EWhere::Table : EWhere::None; }
		if (Who.IsWorkingTill() || Who.CounterMotion.Active || Speed > 18.) { return EWhere::None; }
		if (Claim.SlotKindMask&ESpaceSmartSlotKind::StandVendorCounter) { return EWhere::Staff; }
		if (Claim.SlotKindMask&ESpaceSmartSlotKind::StandCratePickupDrop) { return EWhere::Stand; }
		if (Claim.SlotKindMask&ESpaceSmartSlotKind::StandKioskBrowse)
		{
			if (AimSlot != Claim.SlotId)
			{
				// Not every place where one stands is a counter: a shrine, something to look at, a cart to be loaded.
				static const bool bPriorAims = FParse::Param(FCommandLine::Get(), TEXT("PriorAims"));
				AimSlot = Claim.SlotId; Aim = EWhere::Counter;
				const FString* Kind = !bPriorAims && Who.Site && Who.Site->Patrons() ? Who.Site->Patrons()->KindAt(Claim.SlotId) : nullptr;
				if (Kind && *Kind == TEXT("shrine")) { Aim = EWhere::Shrine; }
				else if (Kind && (*Kind == TEXT("sculpture") || *Kind == TEXT("lookout") || *Kind == TEXT("lens") || *Kind == TEXT("gallery") || *Kind == TEXT("observatory") || *Kind == TEXT("grove"))) { Aim = EWhere::View; }
				else if (Kind && *Kind == TEXT("haul")) { Aim = EWhere::Cart; }
				else if (Kind && *Kind == TEXT("repair")) { Aim = EWhere::Stand; }
				else if (Kind && *Kind == TEXT("browsing")) { Aim = EWhere::Shop; }
				else if (Kind && *Kind == TEXT("chatting")) { Aim = EWhere::Chat; }
			}
			// (Nobody talks to the air: until the other one has come they stand and wait.)
			return Aim == EWhere::Chat && !bInCompany ? EWhere::Stand : Aim;
		}
		return EWhere::None;
	}
	if (Who.Sitting > .05) { return Who.Sitting > .98 ? EWhere::Table : EWhere::None; }
	if (Who.bBentToWork && Who.Crouch > .05) { return EWhere::Floor; }
	if (Who.Crouch > .05) { return EWhere::None; }
	if (Speed > 18.) { return EWhere::Walk; }
	if (RestAs != EWhere::None) { return RestAs; }
	if (bAtShop) { return EWhere::Shop; }
	if (bResting) { return EWhere::Stand; }
	if (Who.ChatWith.IsValid() || Who.StreetPeer.IsValid()) { return EWhere::Chat; }
	return EWhere::Stand;
}

/** Where the job is: the board in front of them, the wall they face. False if there is nothing of the kind. */
bool FSpaceDailyLife::Survey(const ASpaceNpc& Who, const EWhere At)
{
	if (bOrders || RestAs != EWhere::None) { return bWork; }
	if (SurveyedAs == At && Clock-SurveyedAt < 120. && Base.IsValid() && FVector::DistSquared(SurveyFrom, Base->GetComponentTransform().InverseTransformPosition(Who.FloorAt)) < 9. && FVector::DotProduct(SurveyFacing, Who.Facing) > .99)
	{
		// (Still at the same board: it need not be felt over again.)
		WorkLocal = SurveyWork; return bWork = bSurveyFound;
	}
	SurveyedAs = EWhere::None;
	bWork = false;
	const UWorld* World = Who.GetWorld();
	if (!World || At == EWhere::Floor || At == EWhere::Walk || At == EWhere::Watch || At == EWhere::Chat || (At == EWhere::Shop && !FSpaceTownsfolk::Goods()) || At == EWhere::Bench || (At >= EWhere::View && At != EWhere::View)) { return false; }
	const FVector Up = Who.Up, Ahead = FVector::VectorPlaneProject(Who.Facing, Up).GetSafeNormal(), Right = Up^Ahead;
	FVector Floor = Who.FloorAt;
	if (Who.IsArrivedAtSmartSlot() && Who.GetActiveSmartClaim().bHasSeatHip)
	{
		const FVector Hip = Who.GetActiveSmartClaim().SeatHipWorldCm;
		Floor = Hip-Up*FVector::DotProduct(Hip-Floor, Up);
	}
	FCollisionQueryParams Query(SCENE_QUERY_STAT(SpaceDailySurvey), true, &Who);
	for (const FSpaceDailyLife* Other : Everybody()) { if (const ASpaceNpc* Person = Other->Self.Get(); Person && Person->GetWorld() == World && FVector::DistSquared(Person->GetActorLocation(), Floor) < 90000.) { Query.AddIgnoredActor(Person); } }
	if (const APawn* Player = World->GetFirstPlayerController() ? World->GetFirstPlayerController()->GetPawn() : nullptr) { Query.AddIgnoredActor(Player); }
	const auto Keep = [&](const FVector& O, const FVector& Front)
	{
		const FTransform Work(FRotationMatrix::MakeFromXZ(Front, Up).ToQuat(), O);
		Base = Who.Site ? Who.Site->GetRootComponent() : nullptr;
		WorkLocal = Base.IsValid() ? Work.GetRelativeTransform(Base->GetComponentTransform()) : Work;
		return bWork = true;
	};
	FHitResult Hit;
	if (At == EWhere::Stand)
	{
		const auto Wall = [&](const double Height, const double Side)
		{
			const FVector From = Floor+Up*Height+Right*Side+Ahead*8.;
			return World->LineTraceSingleByChannel(Hit, From, From+Ahead*74., ECC_Visibility, Query) && FVector::DotProduct(Hit.ImpactNormal, -Ahead) > .86 ? 8.+Hit.Distance : 0.;
		};
		const double Middle = Wall(127., 0.);
		if (Middle < 36. || Middle > 66.) { return false; }
		const FVector O = Hit.ImpactPoint, Front = FVector::VectorPlaneProject(-Hit.ImpactNormal, Up).GetSafeNormal();
		for (const FVector2D& Try : {FVector2D(112.,0.), FVector2D(139.,0.), FVector2D(127.,16.), FVector2D(127.,-16.)}) { if (FMath::Abs(Wall(Try.X, Try.Y)-Middle) > 6.) { return false; } }
		return Keep(O, Front);
	}
	// A board: how high it is, under whatever stands on it, and where its near edge is.
	const bool bSeated = At == EWhere::Table;
	// (On a bar stool the board is a counter's: as much higher as the seat is.)
	const double Tall = bSeated && Who.IsArrivedAtSmartSlot() && Who.GetActiveSmartClaim().bHasSeatHip ? FMath::Clamp(FVector::DotProduct(Who.GetActiveSmartClaim().SeatHipWorldCm-Who.FloorAt, Up)-52., 0., 32.) : 0.;
	const double Top = bSeated ? 112.+Tall : 138., Low = bSeated ? 58.+Tall : At == EWhere::Shop ? 74. : 82., High = bSeated ? 96.+Tall : 122.;
	if (At == EWhere::View)
	{
		// (Something to lean on while they look: a rail is narrow, so its top is felt for a finger's breadth at a time.)
		for (double Way = 16.; Way < 50.; Way += 1.5)
		{
			const auto Rail = [&](const double Side)
			{
				const FVector From = Floor+Up*Top+Ahead*Way+Right*Side;
				return World->LineTraceSingleByChannel(Hit, From, From-Up*(Top-88.), ECC_Visibility, Query) ? Top-Hit.Distance : 0.;
			};
			const double H = Rail(0.);
			if (H > 90. && H < 116. && FMath::Abs(Rail(18.)-H) < 3. && FMath::Abs(Rail(-18.)-H) < 3.) { return Keep(Floor+Up*H+Ahead*(Way+2.), Ahead); }
		}
		return false;
	}
	const auto Board = [&](const double Way, const double Side)
	{
		const FVector From = Floor+Up*Top+Ahead*Way+Right*Side;
		return World->LineTraceSingleByChannel(Hit, From, From-Up*(Top-Low), ECC_Visibility, Query) && FVector::DotProduct(Hit.ImpactNormal, Up) > .86 ? Top-Hit.Distance : 0.;
	};
	double Level = 0.;
	for (const double Way : {34., 44., 54.})
	{
		double Lowest = 1.e6; int32 Found = 0;
		for (const double Side : {-17., 0., 17.}) { const double H = Board(Way, Side); if (H > Low && H < High) { ++Found; Lowest = FMath::Min(Lowest, H); } }
		if (Found >= 2) { Level = Lowest; break; }
	}
	if (Level <= 0.) { return false; }
	double Edge = 0.;
	for (double Way = 12.; Way < 52.; Way += 3.) { if (FMath::Abs(Board(Way, 0.)-Level) < 3.) { Edge = Way; break; } }
	if (Edge <= 0. || Edge > 46.) { return false; }
	static const bool bPriorClear = FParse::Param(FCommandLine::Get(), TEXT("PriorClear"));
	if (bPriorClear) { return Keep(Floor+Up*Level+Ahead*(Edge+14.), Ahead); }
	// What stands on it already: bowls, goods, a till. The hands and their things go where there is room, a little to one side if need be.
	constexpr int32 Wide = 17, Deep = 7; constexpr double Cell = 5.;
	double High_[Deep][Wide];
	for (int32 Y = 0; Y < Deep; ++Y) for (int32 X = 0; X < Wide; ++X) { High_[Y][X] = Board(Edge+3.+Y*Cell, (X-Wide/2)*Cell); }
	// (The board itself is the lowest that a good part of it agrees on.)
	for (double Try = Level-9.; Try < Level-1.; Try += .5)
	{
		int32 Count = 0;
		for (const auto& Row : High_) { for (const double H : Row) { Count += FMath::Abs(H-Try) < .6; } }
		if (Count >= 14) { Level = Try; break; }
	}
	double Least = 1.e6, ToSide = 0., Further = 0.; int32 InTheWay = 0;
	for (const int32 Side : {0, 1, -1, 2, -2, 3, -3})
	{
		for (const int32 On : {0, 1})
		{
			int32 Stands = 0, Off = 0;
			for (int32 Y = 0; Y < 5; ++Y) for (int32 X = 4; X < 13; ++X)
			{
				const int32 Cx = X+Side, Cy = Y+On;
				const double H = Cx >= 0 && Cx < Wide && Cy < Deep ? High_[Cy][Cx] : 0.;
				if (H > Level+1.3) { ++Stands; } else if (H < Level-1.3) { ++Off; }
			}
			const double Cost = Stands+Off*.35+FMath::Abs(Side)*.45+On*.5;
			if (Cost < Least) { Least = Cost; ToSide = Side*Cell; Further = On*Cell; InTheWay = Stands; }
		}
	}
	// A table laid for somebody is no place for a pad and two elbows: they keep to their lap.
	const bool bRoom = !bSeated || InTheWay <= 3;
	if (bRoom) { Keep(Floor+Up*Level+Ahead*(Edge+14.+Further)+Right*ToSide, Ahead); }
	else { Base = Who.Site ? Who.Site->GetRootComponent() : nullptr; }
	if (Base.IsValid())
	{
		SurveyedAs = At; SurveyedAt = Clock; SurveyWork = WorkLocal; bSurveyFound = bRoom; SurveyFacing = Who.Facing;
		SurveyFrom = Base->GetComponentTransform().InverseTransformPosition(Who.FloorAt);
	}
	return bWork = bRoom;
}

FSpaceDailyLife* FSpaceDailyLife::Buyer(const ASpaceNpc& Who) const
{
	FSpaceDailyLife* Best = nullptr;
	double Least = FMath::Square(290.);
	for (FSpaceDailyLife* Other : Everybody())
	{
		const ASpaceNpc* Person = Other->Self.Get();
		if (Other == this || !Person || Person->GetWorld() != Who.GetWorld() || Other->Place != EWhere::Counter || Other->bDuty || Other->bOrders || Other->Settled < 1.5) { continue; }
		if (Other->Act() != EAct::BarWait && Other->Act() != EAct::BarPoint && Other->Act() != EAct::BarLean && Other->Act() != EAct::BarTalk) { continue; }
		if (Other->Left.ContainsByPredicate([](const FThing& T) { return T.Item == EItem::Glass; })) { continue; } // (served already)
		const FVector To = Person->FloorPoint()-Who.FloorPoint();
		const double Gap = To.SizeSquared();
		if (Gap > Least || To.GetSafeNormal().Dot(Who.GetActorForwardVector()) < .55 || Person->GetActorForwardVector().Dot(Who.GetActorForwardVector()) > -.3) { continue; }
		Least = Gap; Best = Other;
	}
	return Best;
}

/** Begins an act with what is there: what they hold stays in the same hand, what stands before them is taken up from where it stands. */
void FSpaceDailyLife::MakeRoom(const ASpaceNpc& Who)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorMakeRoom"));
	const UWorld* World = Who.GetWorld();
	if (bPrior || !World || !Who.HasAppearance()) { return; }
	const auto Wide = [](const EItem Item) { return Item == EItem::Plate || Item == EItem::Pad || Item == EItem::Board ? 12. : Item == EItem::Bowl || Item == EItem::Coffee || Item == EItem::Tea ? 8.5 : 5.; };
	const FTransform Work = WorkLocal*Base->GetComponentTransform();
	struct FTaken { FVector At; double Wide; };
	TArray<FTaken, TInlineAllocator<16>> Taken;
	for (const FSpaceDailyLife* Other : Everybody())
	{
		const ASpaceNpc* Person = Other->Self.Get();
		if (!Person || Person->GetWorld() != World || FVector::DistSquared(Person->FloorAt, Who.FloorAt) > FMath::Square(320.)) { continue; }
		for (const TArray<FThing>* List : {&Other->Things, &Other->Left}) for (const FThing& One : *List)
		{
			// (Their own from before stays where it is and is taken up again: that is for Start to find.)
			if (One.At < 2 || !One.Part.IsValid() || Other == this) { continue; }
			const FVector P = Work.InverseTransformPosition(One.Part->GetComponentLocation());
			if (FMath::Abs(P.Z) < 9. && P.Size2D() < 75.) { Taken.Add({P, One.Item == EItem::Tray ? 19. : Wide(One.Item)}); }
		}
		// (And where somebody with a cup in the hand will put it back.)
		for (int32 I = 0; I < 2 && Other != this && Other->bWork && Other->Base.IsValid(); ++I)
		{
			const EItem Held = Other->Routine.Now().Item[I];
			if (!OfTheHouse(Held)) { continue; }
			const FVec& Home = Other->Routine.Place(I);
			const FVector P = Work.InverseTransformPosition((Other->WorkLocal*Other->Base->GetComponentTransform()).TransformPosition(FVector(Home.Y, Home.X, Home.Z)));
			if (FMath::Abs(P.Z) < 9. && P.Size2D() < 75.) { Taken.Add({P, Wide(Held)}); }
		}
	}
	if (Taken.IsEmpty()) { return; }
	FCollisionQueryParams Query(SCENE_QUERY_STAT(DailyRoom), true, &Who);
	const FShown& Now = Routine.Now();
	for (int32 I = 0; I < 2; ++I)
	{
		const EItem Item = Now.Item[I] != EItem::None ? Now.Item[I] : Now.Placed[I] != EItem::None ? Now.Placed[I] : (I == 1) != Now.Mirrored ? ActOf(Now.Act).R : ActOf(Now.Act).L;
		if (!OfTheHouse(Item) || Item == EItem::Tray || Item == EItem::Pan || Item == EItem::Bottle || Flat(Item) || Item == EItem::Fork) { continue; }
		const FVec Was = Routine.Place(I);
		const auto Gap = [&](const FVec& P) { double Least = 1.e6; for (const FTaken& T : Taken) { Least = FMath::Min(Least, FVector2D(P.Y-T.At.X, P.X-T.At.Y).Size()-T.Wide-Wide(Item)); } return Least; };
		double Best = Gap(Was);
		if (Best > .5) { continue; }
		FVec Pick = Was;
		for (const double Far : {6., 11., 16., 21., 26.}) for (int32 Turn = 0; Turn < 12 && Best <= .5; ++Turn)
		{
			FVec Try = Was;
			Try.X += Far*FMath::Cos(Turn*UE_PI/6.); Try.Y += Far*FMath::Sin(Turn*UE_PI/6.);
			// (Still before them and in reach, and still on the board.)
			if (Try.Y < Was.Y-7. || Try.Y > Was.Y+17. || FMath::Abs(Try.X) > 32.) { continue; }
			const double Room = Gap(Try);
			if (Room <= Best) { continue; }
			bool bBoard = true;
			for (const FVector2D& Rim : {FVector2D(Wide(Item), 0.), FVector2D(-Wide(Item), 0.), FVector2D(0., Wide(Item)), FVector2D(0., -Wide(Item))})
			{
				FHitResult Hit;
				const FVector At = Work.TransformPosition(FVector(Try.Y+Rim.X, Try.X+Rim.Y, 0.)), Up = Work.GetUnitAxis(EAxis::Z);
				bBoard = bBoard && World->LineTraceSingleByChannel(Hit, At+Up*12., At-Up*4., ECC_Visibility, Query) && FMath::Abs((Hit.ImpactPoint-At).Dot(Up)) < 2.;
			}
			if (bBoard) { Best = Room; Pick = Try; }
		}
		Routine.PutAt(I, Pick);
		Taken.Add({FVector(Pick.Y, Pick.X, 0.), Wide(Item)});
		UE_LOG(LogTemp, Display, TEXT("[daily] %s makes room for a %s: %.0f cm aside, %.0f cm clear"), *Who.GetName(), ANSI_TO_TCHAR(ActOf(Now.Act).Words), FVector2D(Pick.X-Was.X, Pick.Y-Was.Y).Size(), Best);
	}
}

void FSpaceDailyLife::Start(const EAct Act, const bool bFetch, const bool bKeep)
{
	const FAct& Plan = ActOf(Act);
	if (OnceOnly().Contains(Act)) { Did.Add(Act, Clock); }
	int Side = -1;
	if (bKeep) { Side = Plan.R != EItem::None ? (Out->Shown.Item[1] == Plan.R ? 1 : 0) : (Out->Shown.Item[0] == Plan.L ? 1 : 0); }
	// (Whoever has a rifle has it in the hand already: fetched like a pad, the left arm floated before them for a second at every stand-down.)
	static const bool bPriorGun = FParse::Param(FCommandLine::Get(), TEXT("PriorGunPocket"));
	const bool bGun = !bPriorGun && Plan.R == EItem::Gun;
	Routine.Begin(Act, Dice += 7u, bKeep || bGun, bFetch && !bGun && (bPriorGun || !(Plan.R == EItem::Broom || Plan.R == EItem::Mop)), bGun ? 1 : Side);
	if (bFetch && !bKeep && Place == EWhere::Staff && bWork && NeedsWork(Plan) && !OwnWays(Plan)) { Routine.FromBelow(); }
	if (const ASpaceNpc* Who = Self.Get(); Who && OnTheFloor(Act) && !(bOrders && bWork))
	{
		// (The ground at their feet: a case before them, a bag beside.)
		const FTransform Ground(FRotationMatrix::MakeFromXZ(Who->Facing, Who->Up).ToQuat(), Who->FloorAt);
		Base = Who->Site ? Who->Site->GetRootComponent() : nullptr;
		WorkLocal = Base.IsValid() ? Ground.GetRelativeTransform(Base->GetComponentTransform()) : Ground;
		bWork = true;
	}
	const FTransform Work = Base.IsValid() ? WorkLocal*Base->GetComponentTransform() : WorkLocal;
	for (int32 I = 0; I < 2 && bWork; ++I)
	{
		const EItem Item = Routine.Now().Placed[I];
		if (Item == EItem::None) { continue; }
		for (TArray<FThing>* List : {&Things, &Left})
		{
			const int32 Index = List->IndexOfByPredicate([&](const FThing& T)
			{
				if (T.Item != Item || T.At < 2 || !T.Part.IsValid()) { return false; }
				const FVector P = Work.InverseTransformPosition(T.Part->GetComponentLocation());
				return FMath::Abs(P.Y) < 32. && P.X > -14. && P.X < 22. && FMath::Abs(P.Z) < 5.;
			});
			if (Index == INDEX_NONE) { continue; }
			FThing Found = (*List)[Index];
			List->RemoveAtSwap(Index);
			const FVector P = Work.InverseTransformPosition(Found.Part->GetComponentLocation());
			Routine.PutAt(I, {P.Y, P.X, 0.});
			Found.At = 2+I; Found.Side = I;
			Found.Lies = Work.GetRotation().Inverse()*Found.Part->GetComponentQuat();
			Things.Insert(Found, 0);
			break;
		}
	}
	if (const ASpaceNpc* Who = Self.Get(); Who && bWork && Base.IsValid() && !OnTheFloor(Act)) { MakeRoom(*Who); }
}

/** Beside them, on the floor. */
void FSpaceDailyLife::SetDown(const ASpaceNpc& Who, FThing& Thing) const
{
	USceneComponent* Part = Thing.Part.Get();
	USceneComponent* Under = Who.Site ? Who.Site->GetRootComponent() : nullptr;
	if (!Part || !Under) { return; }
	const FVector Up = Who.GetActorUpVector(), Right = Up^Who.Facing;
	FVector Floor;
	const FVector At = Who.FloorAt+Right*(Thing.At ? 34. : -34.)+Who.Facing*4.;
	if (!Who.FloorUnder(At, Floor) || FMath::Abs((Floor-Who.FloorAt).Dot(Up)) > 20.) { Floor = Who.FloorAt+(At-Who.FloorAt)*.8; }
	Part->AttachToComponent(Under, FAttachmentTransformRules::KeepWorldTransform);
	const FVector Front = FVector::VectorPlaneProject(Part->GetComponentQuat().GetAxisX(), Up).GetSafeNormal(UE_SMALL_NUMBER, Who.Facing);
	Thing.Goes = Under->GetComponentTransform().InverseTransformPosition(Floor);
	Thing.Lies = Under->GetComponentQuat().Inverse()*FRotationMatrix::MakeFromZX(Up, Front).ToQuat();
	Thing.At = 9; Thing.Since = 0.; Thing.Slides = .42;
}

bool FSpaceDailyLife::LetFall(const ASpaceNpc& Who, FThing& Thing) const
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCupKept"));
	const EItem Item = Thing.Item;
	USceneComponent* Part = Thing.Part.Get();
	USceneComponent* Under = Who.Site ? Who.Site->GetRootComponent() : nullptr;
	if (bPrior || !bFright || !Part || !Under || (!OfTheHouse(Item) && Item != EItem::Coffee && Item != EItem::Broom && Item != EItem::Mop)) { return false; }
	const FVector Up = Who.GetActorUpVector(), Right = Up^Who.Facing, From = Part->GetComponentLocation();
	const FVector At = From+Right*(Thing.At ? 16. : -16.)+Who.Facing*14.;
	FVector Floor;
	if (!Who.FloorUnder(At, Floor) || FMath::Abs((Floor-Who.FloorAt).Dot(Up)) > 60.) { return false; }
	// (What is long or tall ends up on its side, what is wide on its foot.)
	const bool bLong = Item == EItem::Broom || Item == EItem::Mop, bWide = Item == EItem::Bowl || Item == EItem::Plate || Item == EItem::Pan || Flat(Item) || Item == EItem::Fork;
	const FVector Ahead = FVector::VectorPlaneProject(Part->GetComponentQuat().GetAxisZ(), Up).GetSafeNormal(.05, (Who.Facing+.6*Right).GetSafeNormal());
	const FQuat Lies = bWide ? Resting(Item, Up, Who.Facing, Who.Facing) : bLong ? FRotationMatrix::MakeFromZY(Ahead, Up).ToQuat() : FRotationMatrix::MakeFromZX(Ahead, Up).ToQuat();
	const double Thick = bWide ? .6 : Item == EItem::Mop ? 6.6 : Item == EItem::Broom ? 2.7 : Item == EItem::Pack ? 4.7 : 3.8;
	Part->AttachToComponent(Under, FAttachmentTransformRules::KeepWorldTransform);
	Thing.Was = Part->GetRelativeLocation(); Thing.Held = Part->GetRelativeRotation().Quaternion();
	Thing.Goes = Under->GetComponentTransform().InverseTransformPosition(FVector::VectorPlaneProject(At, Up)+Up*(Floor.Dot(Up)+Thick));
	Thing.Lies = Under->GetComponentQuat().Inverse()*Lies;
	Thing.At = 9; Thing.Since = 0.; Thing.bFalls = true;
	Thing.Slides = FMath::Sqrt(2.*FMath::Max(4., (From-Floor).Dot(Up)-Thick)/981.);
	return true;
}

int32 FSpaceDailyLife::Dropped(const ASpaceNpc& Who) const
{
	return Left.IndexOfByPredicate([&](const FThing& T)
	{
		// (One that is still on its way down is not there yet: taken up then, it stood in the air ever after.)
		return (T.Item == EItem::Bag || T.Item == EItem::Toolbox) && (T.At != 9 || T.Since >= T.Slides) && T.Part.IsValid() && FVector::DistSquared(T.Part->GetComponentLocation(), Who.FloorAt) < FMath::Square(95.);
	});
}

bool FSpaceDailyLife::Fetch(ASpaceNpc& Who, const double Dt)
{
	FetchFor += Dt;
	Who.Pause = FMath::Max(Who.Pause, .4);
	For = FMath::Max(For, 4.);
	FetchLook = Who.Facing;
	if (FetchFor > 9.) { Fetching = 0; return false; }
	const FShown& Now = Routine.Now();
	const bool bResting = Now.Act == EAct::RestBag || Now.Act == EAct::RestToolbox;
	if (Fetching == 1)
	{
		const FTransform Own(FRotationMatrix::MakeFromXZ(Who.Facing, Who.Up).ToQuat(), Who.FloorAt);
		const auto Reach = [](const FVector& P) { return P.X > -6. && P.X < 46. && FMath::Abs(P.Y) > 12. && FMath::Abs(P.Y) < 48.; };
		if (bResting && !Routine.Stopping())
		{
			// It is what they were doing: only sooner. (Unless they have turned or gone on from it since: then it is let go, and
			// they turn back to it like to any other they left. The act still had its place beside the foot, and they squatted with
			// their back to it.)
			static const bool bPriorLeftBehind = FParse::Param(FCommandLine::Get(), TEXT("PriorLeftBehind"));
			const FThing* Down = HasBulky(Now) ? nullptr : Things.FindByPredicate([](const FThing& T) { return T.At >= 2 && (T.Item == EItem::Bag || T.Item == EItem::Toolbox) && T.Part.IsValid(); });
			if (!bPriorLeftBehind && Down && !Reach(Own.InverseTransformPosition(Down->Part->GetComponentLocation()))) { return true; }
			Fetching = 2;
			return false;
		}
		const int32 I = Dropped(Who);
		if (I == INDEX_NONE && bResting && Routine.Stopping()) { return true; } // (just being let go)
		if (I == INDEX_NONE) { Fetching = 0; return false; }
		const FVector P = Own.InverseTransformPosition(Left[I].Part->GetComponentLocation());
		const bool bInReach = Reach(P);
		if (!bInReach)
		{
			// (Turned so that it comes to stand beside the foot, not between them.)
			const FVector To = FVector::VectorPlaneProject(Left[I].Part->GetComponentLocation()-Who.FloorAt, Who.Up).GetSafeNormal(UE_SMALL_NUMBER, Who.Facing);
			FetchLook = FQuat(Who.Up, FMath::DegreesToRadians(P.Y > 0. ? -48. : 48.)).RotateVector(To);
			if (FetchFor < 2.2) { return !Routine.Idle(); }
			if (P.Size2D() > 62.) { Fetching = 0; return false; }
		}
		if (!Routine.Idle()) { return true; }
		const int32 Side = P.Y > 0. ? 1 : 0;
		FThing Thing = Left[I];
		Left.RemoveAtSwap(I);
		const EAct Act = RestOf(Thing.Item);
		Routine.Begin(Act, Dice += 7u, false, false, Side);
		Base = Who.Site ? Who.Site->GetRootComponent() : nullptr;
		WorkLocal = Base.IsValid() ? Own.GetRelativeTransform(Base->GetComponentTransform()) : Own;
		bWork = true;
		Routine.PutAt(Side, {P.Y, P.X, P.Z});
		Thing.At = 2+Side; Thing.Side = Side;
		Thing.Lies = Own.GetRotation().Inverse()*Thing.Part->GetComponentQuat();
		Things.Insert(Thing, 0);
		Last[2] = Last[1]; Last[1] = Last[0]; Last[0] = Act;
		Fetching = 2;
		return false;
	}
	if (!bResting || Routine.Stopping()) { Fetching = 0; return false; }
	const EItem Held = Now.Item[0] != EItem::None ? Now.Item[0] : Now.Item[1];
	if (Held == EItem::None) { if (Routine.StepIndex() != 0) { Routine.Hasten(); } return false; }
	if (Routine.StepIndex() == 1 && Routine.Holds())
	{
		Start(CarryOf(Held), false, true);
		For = 25.+40.*Roll();
		Fetching = 0; Who.Pause = 0.;
		UE_LOG(LogTemp, Display, TEXT("[daily] %s goes back for a %s before leaving, %.1f s"), *Who.GetName(), Held == EItem::Bag ? TEXT("bag") : TEXT("tool box"), FetchFor);
	}
	else if (Routine.StepIndex() == 2) { Routine.Hasten(); }
	return false;
}

EAct FSpaceDailyLife::Choose(const ASpaceNpc& Who, const EWhere At, const bool bUnseen, const bool bKeep)
{
	const uint8 Trade = TradeOf(Who.RawRole);
	const uint8 Posture = PostureAt(At, At == EWhere::Walk);
	const bool bTalks = Who.ChatWith.IsValid() || Who.StreetPeer.IsValid() || Who.OnNeighbourWalk() || (bInCompany && !bAtShop && !bResting);
	TArray<TPair<EAct, double>, TInlineAllocator<48>> List;
	double Sum = 0.;
	// (Every third had a shopping bag. Where one in five about them has one, few take another.)
	static const bool bPriorPorters = FParse::Param(FCommandLine::Get(), TEXT("PriorPorters"));
	int32 About = 0, Bags = 0;
	if (!bPriorPorters && !bKeep)
	{
		for (const FSpaceDailyLife* Other : Everybody())
		{
			const ASpaceNpc* Person = Other != this ? Other->Self.Get() : nullptr;
			if (!Person || Person->GetWorld() != Who.GetWorld() || FVector::DistSquared(Person->GetActorLocation(), Who.GetActorLocation()) > FMath::Square(2500.)) { continue; }
			++About; Bags += Other->Out->Shown.Item[0] == EItem::Bag || Other->Out->Shown.Item[1] == EItem::Bag;
		}
	}
	const bool bManyBags = Bags > 0 && Bags*5 >= About;
	const bool bInLine = At == EWhere::Stand && Who.GetWorld() && Who.GetWorld()->GetTimeSeconds() < InLineTill;
	static const bool bPriorBelow = FParse::Param(FCommandLine::Get(), TEXT("PriorBelow")), bPriorActs = FParse::Param(FCommandLine::Get(), TEXT("PriorActs"));
	// Early and late they are cold and tired.
	const double Hour = Who.Site ? Who.Site->GetSiteTimeOfDayHours() : 12., Late = FMath::Max(FMath::SmoothStep(20., 23., Hour), 1.-FMath::SmoothStep(6., 9., Hour));
	for (const FOffer& Offer : Offers)
	{
		if (Offer.Where != At || !(Offer.Trades&Trade)) { continue; }
		const FAct& Plan = ActOf(Offer.Act);
		double Weight = Offer.Weight;
		// (The gestures of a talk are captured ones, SpaceBodyTalkMoves.h, and play while there is nothing here for the hands to do. -PriorTalkMoves)
		if (At == EWhere::Chat && (Offer.Act == EAct::TalkHands || Offer.Act == EAct::TalkOne || Offer.Act == EAct::TalkHip) && SpaceTalkMoves::On())
		{
			if (!bKeep) { Sum += Weight; List.Emplace(EAct::None, Weight); }
			continue;
		}
		// (Nobody has a bag on a strap across the back: they walked with a fist at the chest that held nothing.)
		static const bool bPriorStrap = FParse::Param(FCommandLine::Get(), TEXT("PriorStrap"));
		if (Offer.Act == EAct::Strap && !bPriorStrap) { continue; }
		if (Offer.Act == EAct::ShopPick && (bPicks || (FSpaceStallPlaces::On() && At == EWhere::Shop && bWork)) && Last[0] != EAct::ShopPick) { Weight *= 7.; }
		// (Everybody in the street had something in the hand or at the ear. Most people simply walk, each in their own manner.)
		if (Offer.Act == EAct::None && At == EWhere::Walk && !bTalks && FSpaceTownsfolk::Strolls()) { Weight *= 7.; }
		if (Offer.Act != EAct::None)
		{
			if (!Suits(Plan, Posture) || (OfRain(Offer.Act) && !bWet)) { continue; }
			if (bPriorActs && Offer.Act >= EAct::PanelGrind) { continue; }
			if ((Offer.Act == EAct::KneelFriend) != bFriend && At == EWhere::Floor) { continue; }
			if (OfTwo(Offer.Act) && !bCross) { continue; }
			if (Offer.Act == EAct::CarryCup && CupToSeat() && Who.bHasSmartClaim && Who.GetActiveSmartClaim().bHasSeatHip) { Weight *= 6.; }
			if (bManyBags && (Plan.R == EItem::Bag || Plan.L == EItem::Bag) && !HasBulky(Out->Shown)) { Weight *= .15; }
			Weight *= HourShare(Offer.Act, Hour);
			// (Under a brim it does not rain in their eyes, and an arm over the brow would go through the straw.)
			if (Hat > 0 && (Offer.Act == EAct::RainArm || Offer.Act == EAct::RainCollar)) { continue; }
			if (bWet && OfFairWeather(Offer.Act)) { Weight *= .12; }
			// (One in seven of those who strolled had their hands empty. In a street it is one in two or three.)
			if (At == EWhere::Walk && FSpaceTownsfolk::Goods() && (Plan.R != EItem::None || Plan.L != EItem::None)) { Weight *= .6; }
			if (Offer.Act == EAct::WarmHands || Offer.Act == EAct::Yawn) { Weight *= bWet && Offer.Act == EAct::WarmHands ? 1. : Late; }
			// (On the way to a seat, one bag at most: getting up again they take up one.)
			if (Who.bHasSmartClaim && Bulky(Plan.R) && Bulky(Plan.L)) { continue; }
			if (bInLine)
			{
				static const EAct NotThere[] = {EAct::CheckList, EAct::CountCrates, EAct::Sweep, EAct::BroomCarry, EAct::PadReport, EAct::HoseCoil, EAct::Mop, EAct::TallyWalk, EAct::Stretch, EAct::StretchUp, EAct::StretchTwist};
				if (NeedsWork(Plan) || MakeArrayView(NotThere).Contains(Offer.Act)) { continue; }
				if (Offer.Act == EAct::LookAround || Offer.Act == EAct::WristCheck || Offer.Act == EAct::HipOne) { Weight *= 1.8; }
			}
			// (People who wait and have nothing in their hands do something with them. Everybody stood with their arms down. -PriorWaitHands.)
			static const bool bPriorWaitHands = FParse::Param(FCommandLine::Get(), TEXT("PriorWaitHands"));
			if (!bPriorWaitHands && At == EWhere::Stand) { Weight *= Offer.Act == EAct::HandsFront ? 2. : Offer.Act == EAct::HoldElbow ? 1.9 : Offer.Act == EAct::ThumbsBelt ? 1.7 : 1.; }
			if (bKeep)
			{
				const EItem L = Out->Shown.Item[0], R = Out->Shown.Item[1];
				const bool bSame = Plan.R == R && Plan.L == L, bOther = Plan.Mirrors && Plan.R == L && Plan.L == R;
				if ((!bSame && !bOther) || Plan.Second != EItem::None) { continue; }
			}
			// (Behind a counter it comes up from under it.)
			else if (!bUnseen && At == EWhere::Staff && bWork && Plan.Second == EItem::None && !bPriorBelow) {}
			else if (!bUnseen && Conjures(Plan) && !(Small(Plan.R) && Small(Plan.L) && !Plan.RestR && !Plan.RestL)) { continue; }
			// (A crate, or a broom, is something they were at before anybody looked.)
			if (NeedsWork(Plan) && !bWork && At != EWhere::Floor && !OnTheFloor(Offer.Act)) { continue; }
			if (!SpaceDailyProps::Ready(Plan.R) || !SpaceDailyProps::Ready(Plan.L) || !SpaceDailyProps::Ready(Plan.Second)) { continue; }
			for (int32 I = 0; I < 3; ++I) { if (Last[I] == Offer.Act) { Weight *= I ? .4 : .08; } }
			// (A thing people do once, and not again for a good minute: somebody passed a tool box from hand to hand seventeen times in a minute and a half. -PriorOnceOnly.)
			if (!OnceOnly().IsEmpty() && OnceOnly().Contains(Offer.Act)) { if (const double* Then = Did.Find(Offer.Act); Then && Clock-*Then < (55.+70.*((Taste_(Who, Offer.Act) >> 9)%1000)*.001)*(CalmBags() && WithBag(Offer.Act) ? 2.4 : 1.)) { continue; } }
			if (At == EWhere::Walk && InTalk(Offer.Act) && !bTalks) { continue; }
			if (Offer.Act == EAct::HandOver && !Buyer(Who)) { continue; }
			if ((Offer.Act == EAct::BarDrink || Offer.Act == EAct::BarMug || Offer.Act == EAct::BarTea) && Expects > 0.) { continue; }
			// Nobody does what the person beside them is doing.
			for (const FSpaceDailyLife* Other : Everybody())
			{
				if (Other == this || Other->Act() != Offer.Act) { continue; }
				const ASpaceNpc* Person = Other->Self.Get();
				if (Person && Person->GetWorld() == Who.GetWorld() && FVector::DistSquared(Person->GetActorLocation(), Who.GetActorLocation()) < FMath::Square(1100.)) { Weight *= .12; }
			}
			// Everybody has their own ways: some are always at a pad, some never.
			const uint32 Taste = HashCombineFast(Who.AppearanceSeed, static_cast<uint32>(Offer.Act)*2654435761u);
			Weight *= .35+1.5*((Taste >> 7)%1000)*.001;
			if (bTalks && (Offer.Act == EAct::TableTalkCup || Offer.Act == EAct::TableGlass || Offer.Act == EAct::TableTalk || Offer.Act == EAct::BarTalk)) { Weight *= 5.; }
			else if (bTalks && Alone(Offer.Act)) { continue; }
			else if (!bTalks && (Offer.Act == EAct::TableTalkCup || Offer.Act == EAct::TableGlass || Offer.Act == EAct::TableTalk || Offer.Act == EAct::BarTalk)) { Weight *= .15; }
		}
		if (Weight <= 0.) { continue; }
		Sum += Weight;
		List.Emplace(Offer.Act, Weight);
	}
	// (Mostly it simply hangs from the hand.)
	if (bKeep && CalmBags() && (At == EWhere::Stand || At == EWhere::Chat) && Out->Shown.Item[0] != Out->Shown.Item[1])
	{
		const EItem Has = Out->Shown.Item[0] != EItem::None ? Out->Shown.Item[0] : Out->Shown.Item[1];
		if (Has == EItem::Bag || Has == EItem::Toolbox) { List.Emplace(CarryOf(Has), 3.5); Sum += 3.5; }
	}
	double Pick = Roll()*Sum;
	for (const auto& One : List) { if ((Pick -= One.Value) <= 0.) { return One.Key; } }
	// (Nothing left to do with what they hold: then they hold it.)
	if (bKeep && !OnceOnly().IsEmpty() && Out->Shown.Item[0] != Out->Shown.Item[1])
	{
		const EItem Has = Out->Shown.Item[0] != EItem::None ? Out->Shown.Item[0] : Out->Shown.Item[1];
		if ((Has == EItem::Bag || Has == EItem::Toolbox) && Suits(ActOf(CarryOf(Has)), Posture)) { return CarryOf(Has); }
	}
	return EAct::None;
}

bool FSpaceDailyLife::Laden() const { return (Errand && Errand->Hauling()) || (Bulky(Out->Shown.Item[0]) && Bulky(Out->Shown.Item[1])); }

double FSpaceDailyLife::Haste() const
{
	const ASpaceNpc* Who = Self.Get();
	// (A load sets its own pace.)
	if (Errand && Errand->Hauling()) { return FMath::Clamp(SpaceCarry::LoadOf(Errand->What()).Pace/126., .62, 1.); }
	if (LeavesFor > 0.) { return 1.3; }
	if (Who && Who->GetWorld() && FSpaceTownsfolk::Strolls() && !bDuty && !bOrders)
	{
		if (const double Now = Who->GetWorld()->GetTimeSeconds(); Now < GlanceTill) { return 1.-.34*FMath::SmoothStep(0., .7, FMath::Min(Now-GlanceFrom, GlanceTill-Now)); }
		// (One in nine has somewhere to be.)
		if (!bWet && !bInCompany && Who->Errand != ASpaceNpc::EErrand::Browse && HashCombineFast(Who->AppearanceSeed, 0x51c3a7u)%9u == 0u) { return 1.2; }
	}
	if (!bWet || !Who || bInCompany || bDuty || bOrders) { return 1.; }
	const uint32 Mine = HashCombineFast(Who->AppearanceSeed, 0x7a1f03u)%100u;
	return Mine < 35 ? 1. : 1.08+.0034*(Mine-35);
}

bool FSpaceDailyLife::StepRound(ASpaceNpc& Who, const FVector& Other, const FVector& Ahead, const double Dt)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStandOff"));
	if (bPrior || !Who.GetWorld()) { return false; }
	HeldUp = Clock-HeldAt > .4 ? 0. : HeldUp+Dt;
	HeldAt = Clock;
	const FVector Up = Who.Up, Right = Up^Ahead;
	const FVector There = Other-Up*(Other-Who.FloorAt).Dot(Up);
	if (RoundFor > 0.) { RoundFor -= Dt; return FVector::DistSquared(There, Who.FloorAt) > 52.*52.; }
	const uint32 Mine = HashCombineFast(Who.AppearanceSeed, 0x51de57u)%100u;
	if (HeldUp < .45+.013*Mine || Who.Way.IsEmpty() || FVector::DistSquared(Who.Way.Last(), There) < 130.*130.) { return false; }
	FCollisionQueryParams Query(SCENE_QUERY_STAT(DailyStepRound), false, &Who);
	if (const APlayerController* PC = Who.GetWorld()->GetFirstPlayerController(); PC && PC->GetPawn()) { Query.AddIgnoredActor(PC->GetPawn()); }
	const FQuat Upright = FQuat::FindBetweenNormals(FVector::UpVector, Up);
	const auto Clear = [&](const FVector& A, const FVector& B)
	{
		return !Who.GetWorld()->SweepTestByChannel(A+Up*98., B+Up*98., Upright, ECC_Pawn, FCollisionShape::MakeCapsule(20.f, 62.f), Query);
	};
	// The side they are on already, if there is room; else the other.
	const double Near = (Who.FloorAt-There).Dot(Right) >= 0. ? 1. : -1.;
	for (const double Side : {Near, -Near})
	{
		FVector Beside, Past;
		if (!Who.FloorUnder(There+Right*Side*88., Beside) || !Who.FloorUnder(There+Right*Side*46.+Ahead*135., Past)) { continue; }
		if (FMath::Abs((Beside-Who.FloorAt).Dot(Up)) > 17. || FMath::Abs((Past-Who.FloorAt).Dot(Up)) > 22. || !Clear(Who.FloorAt, Beside) || !Clear(Beside, Past)) { continue; }
		while (Who.Way.Num() > 1 && (Who.Way[0]-There).Dot(Ahead) < 120. && FVector::DistSquared(Who.Way[0], There) < 260.*260.) { Who.Way.RemoveAt(0); }
		Who.Way.Insert(Past, 0); Who.Way.Insert(Beside, 0);
		RoundFor = 5.; HeldUp = 0.;
		if (Roll() < .6) { if (Routine.Idle() || FreeHands()) { Once(EAct::Pardon, 2.2); } else { Nod(); } }
		return true;
	}
	HeldUp = 0.; // (no room on either side: they wait, and look again)
	return false;
}

double FSpaceDailyLife::EaseTurn(ASpaceNpc& Who, const double Left, const double Share, const double Dt, const bool bArmed)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCalmTurn"));
	// (Somebody further off is only seen to seven times a second: left out here, they were round by 100 degrees at the next look.)
	static const bool bPriorSeldom = FParse::Param(FCommandLine::Get(), TEXT("PriorTurnSeldom"));
	if (bPrior || !Who.Daily || Left < 1.e-4 || Dt <= 0. || Dt > (bPriorSeldom ? .12 : .35)) { return Share; }
	if (!Who.HasVisibleAppearance(.5f))
	{
		// (Near by they may be in the picture all the same, or step into it: somebody taken for unseen came round at 500 degrees a second, arms flying.)
		static const bool bPriorUnseen = FParse::Param(FCommandLine::Get(), TEXT("PriorUnseenTurn")), bTell = FParse::Param(FCommandLine::Get(), TEXT("BodyTape"));
		if (bTell && Left > .5 && Who.Daily->Turning < .2 && SeenCm(Who) < 1500.) { UE_LOG(LogTemp, Display, TEXT("[unseen turn] %u %s: %.0f degrees to go, %.0f cm off, body %d visible %d, drawn %.2f s ago"), Who.GetUniqueID(), *Who.GetName(), FMath::RadiansToDegrees(Left), SeenCm(Who), Who.BodyMesh() && Who.BodyMesh()->bRenderInMainPass, Who.BodyMesh() && Who.BodyMesh()->IsVisible(), Who.BodyMesh() ? Who.GetWorld()->GetTimeSeconds()-Who.BodyMesh()->GetLastRenderTime() : -1.); }
		if (bPriorUnseen || SeenCm(Who) > 3000.) { return Share; }
	}
	double& Rate = Who.Daily->Turning;
	// (Called to arms they come round fast, but the feet still have to follow: 37 degrees in one frame was a flick.)
	static const bool bPriorHeadFirst = FParse::Param(FCommandLine::Get(), TEXT("PriorHeadFirst")); // (at ease the head is there first)
	const double Wanted = FMath::Min(Share*Left/Dt, bArmed ? 7. : bPriorHeadFirst ? 3.5 : 2.9);
	Rate = Wanted > Rate ? FMath::Min(Wanted, Rate+(bArmed ? 60. : bPriorHeadFirst ? 13. : 9.)*Dt) : Wanted;
	return FMath::Min(1., Rate*Dt/Left);
}

bool FSpaceDailyLife::Tick(ASpaceNpc& Who, USpaceAnimInstance& Pose, const double Dt, const double Speed, const bool bArmed, FName& Held)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorDaily"));
	const FString Holding = Held.ToString();
	// (A crate used to be worn from morning to night, talking and all. Loads are fetched and set down now; between two of them the hands are free.)
	static const bool bPriorCrate = FParse::Param(FCommandLine::Get(), TEXT("PriorCrate"));
	const bool bCrate = Holding.Contains(TEXT("cargo_crate")), bWorn = bCrate && !bPriorCrate && Who.bIsMetaHumanBody;
	if (bPrior || (!Who.Daily && (!Who.Site || FSpaceDailyLife::SeenCm(Who) > 9000.)) || (bCrate && !bWorn))
	{
		if (Who.Daily && !Who.Daily->bOrders) { Who.Daily.Reset(); }
		Pose.Daily.Reset();
		return false;
	}
	SpaceDailyCapture::Load();
	if (!Who.Daily) { Who.Daily = MakeShared<FSpaceDailyLife>(); }
	FSpaceDailyLife& Life = *Who.Daily;
	if (!Life.Self.IsValid())
	{
		Life.Self = &Who;
		Life.Dice = (Who.AppearanceSeed+static_cast<uint32>(Who.SmartClaimantId)*7919u)*747796405u+2891336453u;
		Life.Wait = .4+2.2*Life.Roll();
		Life.bCupFirst = CupToSeat() && Who.bHasSmartClaim && Who.GetActiveSmartClaim().bHasSeatHip && !Who.IsArrivedAtSmartSlot() && !SpaceDailyRain::Falls();
		Life.StreetWait = 2.+26.*Life.Roll();
	}
	Life.Clock += Dt;
	const bool bUnseen = !Life.bPlain && ((Life.Clock < .5 && FSpaceDailyLife::SeenCm(Who) > 3000.) || !Who.HasVisibleAppearance(.4f) || FSpaceDailyLife::SeenCm(Who) > 4200.);
	// (Startled by a shot they went down with the crate still in their arms: nobody had told this part of them.)
	const bool bAlarm = bArmed || Who.Mood != ASpaceNpc::EMood::Calm || Who.IsFleeing() || GFrameCounter <= Life.FrightFrame+1;
	Life.bFright = bAlarm;
	Life.Afoot(Who, Dt);
	Life.Soles(Who, Speed);
	Life.Ashore(Who, Dt);
	if (Life.Errand && bAlarm) { Life.Errand->Drop(Who); }
	const bool bLoaded = Life.Errand && Life.Errand->Busy();
	const EWhere At = Life.Where(Who, Speed);
	if (Life.Aim == EWhere::Chat && Life.AimSlot != INDEX_NONE)
	{
		// The two of a pair of places made for it: whoever stands facing them, and each has the word for a while.
		const bool bHere = Who.IsArrivedAtSmartSlot() && Who.GetActiveSmartClaim().SlotId == Life.AimSlot;
		const ASpaceNpc* With = nullptr;
		for (const FSpaceDailyLife* Other : bHere ? Everybody() : TArray<FSpaceDailyLife*>())
		{
			const ASpaceNpc* Person = Other->Self.Get();
			if (!Person || Person == &Who || Person->GetWorld() != Who.GetWorld() || Other->Aim != EWhere::Chat || !Person->IsArrivedAtSmartSlot()) { continue; }
			const FVector To = Person->FloorPoint()-Who.FloorPoint();
			if (To.SizeSquared() < FMath::Square(150.) && To.GetSafeNormal().Dot(Who.GetActorForwardVector()) > .6) { With = Person; break; }
		}
		if (With)
		{
			const uint32 Both = static_cast<uint32>(Life.AimSlot+With->GetActiveSmartClaim().SlotId)*2654435761u;
			const double Turn = Who.GetWorld()->GetTimeSeconds()/(4.6+(Both%29)*.1)+(Both%17);
			if (Who.SmartClaimantId < With->SmartClaimantId) { FSpaceDailyStreet::DeedsAt(Who, *const_cast<ASpaceNpc*>(With), Dt); }
			Life.Join(true, (static_cast<int64>(Turn)&1) == (Life.AimSlot < With->GetActiveSmartClaim().SlotId ? 1 : 0), false);
		}
		else { Life.Join(false, false, false); }
		if (!bHere) { Life.AimSlot = INDEX_NONE; Life.Aim = EWhere::None; }
	}
	// (What they did along the way was meant for the way. Somebody who had stopped at a table stood "looking about" beside it for a minute.)
	static const bool bPriorStandStill = FParse::Param(FCommandLine::Get(), TEXT("PriorStandStill"));
	if (!bPriorStandStill && Life.Place == EWhere::Walk && At != EWhere::Walk && At != EWhere::None && !bAlarm && !Life.bOrders && !Life.bDuty && !StillHeld(Life.Routine.Act())) { Life.For = FMath::Min(Life.For, 4.+9.*Life.Roll()); }
	Life.Settled = At == Life.Place ? Life.Settled+Dt : 0.;
	if (At == EWhere::Stand && TradeOf(Who.RawRole) == Worker && !bAlarm && !Life.bOrders && !Life.bDuty) { Life.LookRound(Who); }
	Life.SinceShop = (At == EWhere::Shop || At == EWhere::Counter) && Life.Settled > 6. ? 0. : Life.SinceShop+Dt;
	Life.Place = At;
	// (At a window, a cart, a shrine, a machine there is no counter at all: what the hands do there is these acts' own affair, and between them they hang.)
	static const bool bStallHands = !FParse::Param(FCommandLine::Get(), TEXT("PriorStallHands")); // (SpaceNpcMind.cpp has the other half)
	if (At != EWhere::Counter && At != EWhere::Staff) { Life.bNoBoard = bStallHands && At != EWhere::Walk && Who.IsArrivedAtSmartSlot() && !Who.GetActiveSmartClaim().bHasSeatHip; }
	// (With company they have the manners the talk gives them, but a rifle stays where it was.)
	const bool bCompany = At != EWhere::Watch && (Who.bInDialogue || Pose.Bridge.GreetingSecondsLeft > 0.f || Pose.Bridge.RoundHand.Active || Who.IsPatching()) && Life.Telling <= 0.;
	Life.Telling = FMath::Max(0., Life.Telling-Dt);

	FNow Now;
	Now.bHurry = bAlarm || At == EWhere::None;
	// With a cup to a seat: it stays in the hand while they turn and sit down. (It was gone in a third of a second, in front of everybody.)
	const bool bToSeat = CupToSeat() && !bAlarm && Who.bHasSmartClaim && Who.GetActiveSmartClaim().bHasSeatHip && !Life.bOrders;
	if (Life.bCupFirst)
	{
		if (!bToSeat || Life.Clock > 2. || !Life.Routine.Idle() || Who.IsArrivedAtSmartSlot()) { Life.bCupFirst = false; }
		else if (At == EWhere::Walk && SpaceDailyProps::Ready(EItem::Coffee)) { Life.bCupFirst = false; Life.Start(EAct::CarryCup, false, false); Life.Routine.Settled(); }
	}
	const bool bCup = bToSeat && Life.WithCup() && !Life.Routine.Stopping();
	if (bCup)
	{
		Life.For = FMath::Max(Life.For, 5.);
		if (At == EWhere::None) { Now.bHurry = false; }
		else if (At == EWhere::Table && Life.Settled > .3 && Life.Routine.Holds() && Life.Survey(Who, At))
		{
			Life.Start(EAct::TableCoffee, false, true);
			Life.For = 24.+36.*Life.Roll();
			Life.Last[2] = Life.Last[1]; Life.Last[1] = Life.Last[0]; Life.Last[0] = EAct::TableCoffee;
		}
	}
	Now.bSpeaking = Pose.Bridge.bIsSpeaking || (Life.bInCompany && Life.bSaying);
	Now.bListening = !Now.bSpeaking;
	Now.bWalking = At == EWhere::Walk;
	Now.bUpright = (PostureAt(At, Now.bWalking)&(Standing|Walking)) != 0;
	Life.Routine.bUpright = Now.bUpright;
	// (Near by they may be in the picture although no body of theirs has been drawn lately: a new one was just put on them. What they did vanished at once.)
	static const bool bPriorDrop = FParse::Param(FCommandLine::Get(), TEXT("PriorUnseenDrop"));
	const bool bNoneSees = !Who.HasVisibleAppearance(.4f) && (bPriorDrop || FSpaceDailyLife::SeenCm(Who) > 3000.);
	// Somebody nobody sees is moved on twice a second, and in one such step they are up and out of the seat, with the table behind them.
	// (They used to drink on, on their feet, the arm going back through the chest for the mug.)
	if (!OldPostures() && !Life.Routine.Idle() && At != EWhere::None && (ActOf(Life.Routine.Act()).Postures&Seated) && !Suits(ActOf(Life.Routine.Act()), PostureAt(At, At == EWhere::Walk)))
	{
		if (Life.Routine.Now().Weight >= 1.) { UE_LOG(LogTemp, Display, TEXT("[daily] %s is out of the seat: no more of \"%s\"%s"), *Who.GetName(), ANSI_TO_TCHAR(ActOf(Life.Routine.Act()).Words), bUnseen ? TEXT(" (unseen)") : TEXT("")); }
		if (bNoneSees) { Life.Routine = {}; }
		else if (bAlarm || bUnseen || !Life.TakesAlong(Who)) { Now.bHurry = true; }
	}
	if (StillHeld(Life.Routine.Act()) && bNoneSees) { Life.Routine = {}; }
	if (!Life.Routine.Idle())
	{
		const FAct& Plan = ActOf(Life.Routine.Act());
		const bool bGun = Plan.R == EItem::Gun;
		const uint8 Posture = PostureAt(At, At == EWhere::Walk || (At == EWhere::Watch && Speed > 18.));
		const bool bFits = (Suits(Plan, Posture) || (bCup && At == EWhere::Table)) && bGun == (At == EWhere::Watch); // (no table there: they sit and hold it)
		Life.For -= Dt;
		// (What stands on a fire is not left after half a minute, least of all while somebody watches.)
		if (Life.For <= 0. && !bAlarm && !Life.bOrders && !Life.Routine.Stopping() && (Plan.Id == EAct::CookPan || Plan.Id == EAct::Chop) && At == EWhere::Staff && Life.Roll() < .75) { Life.For = 18.+24.*Life.Roll(); }
		const bool bLeaving = At == EWhere::Table && Who.BenchVisit && Who.SmartDwellLeft < 4.5 && !Life.bOrders;
		Now.bStop = !bFits || bCompany || Life.For <= 0. || bLeaving;
		const bool bTalks = Who.ChatWith.IsValid() || Who.StreetPeer.IsValid() || Who.OnNeighbourWalk() || (Life.bInCompany && !Life.bAtShop && !Life.bResting);
		if (bTalks && !Life.bWasTalking && !Life.bOrders && !Life.bDuty && !bGun)
		{
			// Somebody has joined them: the pad goes away at once, anything else before long.
			Life.For = FMath::Min(Life.For, Alone(Plan.Id) ? .1 : .6+2.4*Life.Roll());
		}
		Life.bWasTalking = bTalks;
		// A rifle goes straight from one carry to the next, and on one knee the next tool comes as the last one is away: nothing in
		// between belongs to either. (Under orders, whatever they are at already goes on.)
		const bool bEasy = bFits && !bAlarm && !bCompany && !Life.bDuty;
		const EAct Due = Life.bOrders && !Life.Orders.IsEmpty() ? Life.Orders[Life.Order%Life.Orders.Num()] : EAct::None;
		if (bEasy && Life.bOrders && Life.For <= 0. && Due == Plan.Id && !Life.Routine.Stopping())
		{
			++Life.Order; Life.For = Life.Each; Now.bStop = false;
		}
		else if (bEasy && ((bGun && Life.For <= 0. && Life.Routine.Holds() && !Life.Routine.Stopping()) || ((At == EWhere::Floor || At >= EWhere::Rail) && Life.Routine.Leaving())))
		{
			const EAct Next = Life.bOrders ? Due : Life.Choose(Who, At, bUnseen);
			if (Next != EAct::None && Suits(ActOf(Next), Posture) && (ActOf(Next).R == EItem::Gun) == bGun)
			{
				if (Life.bOrders) { ++Life.Order; }
				if (!bGun) { Life.ClearUp(Who, false); }
				if (bGun) { Life.Routine.Begin(Next, Life.Dice += 7u, true, false, 1); }
				else { Life.Start(Next, !bUnseen, false); }
				Life.For = Life.bOrders ? Life.Each : bGun ? 40.+70.*Life.Roll() : 14.+24.*Life.Roll();
				Life.Last[2] = Life.Last[1]; Life.Last[1] = Life.Last[0]; Life.Last[0] = Next;
				Now.bStop = false;
			}
		}
		else if (bEasy && bGun && Life.For <= 0. && !Life.Routine.Stopping()) { Now.bStop = false; } // (as soon as the hands are there)
		if (Life.Expects > 0.) { Life.Expects -= Dt; Life.For = FMath::Max(Life.For, .5); Now.bStop = !bFits || bCompany; }
		if (const bool bDowns = Plan.Id == EAct::RestBag || Plan.Id == EAct::RestToolbox; CalmBags() && !Life.bOrders && !Life.Fetching && bDowns && (At == EWhere::Stand || At == EWhere::Chat || (BagsAnywhere() && bFits && At != EWhere::Walk)))
		{
			// (Put down for five seconds it was not worth the stooping. It stays there for a while, and once it is up again that was that.)
			const bool bInHand = HasBulky(Life.Routine.Now());
			if (!bInHand && !Life.bBagDown && Life.Routine.Holds() && Life.Routine.StepIndex() == 3) { Life.bBagDown = true; Life.Routine.Keep(12.+20.*Life.Roll()); }
			else if (bInHand && Life.bBagDown && Life.Routine.Holds() && Life.Routine.StepIndex() == 1) { Life.bBagDown = false; Life.For = FMath::Min(Life.For, 0.); Now.bStop = !Life.Routine.Stopping(); }
		}
		else { Life.bBagDown = false; }
		// (Stood down for a moment: it is taken up again before anything else begins.)
		const bool bOnFeet = At == EWhere::Walk || At == EWhere::Stand || At == EWhere::Chat;
		if (Now.bStop && bFits && !bAlarm && !bCompany && (Plan.Id == EAct::RestBag || Plan.Id == EAct::RestToolbox) && !HasBulky(Life.Routine.Now()) && !Life.Routine.Stopping())
		{
			Life.Routine.Hasten(); Now.bStop = false;
		}
		// What is too big for a pocket stays in the hand, whatever they do next.
		if (Now.bStop && !bAlarm && !Life.bDuty && At != EWhere::None && HasBulky(Life.Routine.Now()) && !Life.Routine.Stopping()
			&& (!Life.bOrders || (Due != EAct::None && (ActOf(Due).R == Life.Routine.Now().Item[0] || ActOf(Due).R == Life.Routine.Now().Item[1]))))
		{
			// (Not in the middle of a movement: from where the hands are at rest.)
			const bool bMay = Life.Routine.Holds() && !bCompany;
			EAct Next = !bMay ? EAct::None : Life.bOrders ? Due : Life.Settled > .15 ? Life.Choose(Who, At, false, true) : EAct::None;
			// Off again with it: whatever they did with it on the spot is over.
			if (bMay && !bFits && bOnFeet && Next == EAct::None && Life.Routine.Now().Item[0] != Life.Routine.Now().Item[1] && (Plan.R == EItem::Bag || Plan.R == EItem::Toolbox)) { Next = CarryOf(Plan.R); }
			if (Next != EAct::None && Next != Plan.Id)
			{
				static const bool bWaitTrace = FParse::Param(FCommandLine::Get(), TEXT("WaitTrace"));
				if (bWaitTrace)
				{
					UE_LOG(LogTemp, Display, TEXT("[acts] %u goes from %s to %s: %.1f s left, fits %d, company %d, talks %d, place %d, there for %.1f s, speed %.0f, step %d"), Who.GetUniqueID(), ANSI_TO_TCHAR(Plan.Words), ANSI_TO_TCHAR(ActOf(Next).Words),
						Life.For, int32(bFits), int32(bCompany), int32(bTalks), static_cast<int32>(At), Life.Settled, Speed, Life.Routine.StepIndex());
				}
				if (Life.bOrders) { ++Life.Order; }
				Life.Start(Next, false, true);
				Life.Last[2] = Life.Last[1]; Life.Last[1] = Life.Last[0]; Life.Last[0] = Next;
				Life.For = Life.bOrders ? Life.Each : 12.+20.*Life.Roll();
				if (!Life.bOrders && (At == EWhere::Stand || At == EWhere::Chat)) { Life.For = BagFor(Next, Life.Roll(), Life.For); }
				if (!Life.bOrders && Life.Last[0] == EAct::ShopPick) { Life.For = FMath::Max(Life.For, 18.); } // (long enough for it to go back where it lay)
				Now.bStop = false;
			}
			else if (!bCompany && !bMay && (bFits || bOnFeet)) { Now.bStop = false; }
			else if (!bCompany && !bFits && bOnFeet && Life.Settled <= .15) { Now.bStop = false; }
			else if (bFits) { Life.For = FMath::Max(Life.For, 4.+8.*Life.Roll()); Now.bStop = false; }
		}
	}
	else
	{
		// (Between two things they do they are still with the same person. As if the other had only just come, whatever they began in a talk was over after two
		// seconds and a half: a hand on the hip, the arms crossed, both hands on the hips, all in half a minute. -PriorTalkCut.)
		static const bool bPriorTalkCut = FParse::Param(FCommandLine::Get(), TEXT("PriorTalkCut"));
		Life.bWasTalking = !bPriorTalkCut && (Who.ChatWith.IsValid() || Who.StreetPeer.IsValid() || Who.OnNeighbourWalk() || (Life.bInCompany && !Life.bAtShop && !Life.bResting));
		Life.Expects = FMath::Max(0., Life.Expects-Dt);
	}

	if (Life.Clock >= Life.SkyAt)
	{
		Life.SkyAt = Life.Clock+1.1+.8*Life.Roll();
		const bool bNow = SpaceDailyRain::Falls() && FSpaceDailyLife::SeenCm(Who) < 9000. && Who.Sitting < .5 && !Who.IsArrivedAtSmartSlot() && Who.GetWorld() && !SpaceDailyRain::Roofed(*Who.GetWorld(), Who.FloorAt, Who.Up, &Who);
		// (It is noticed soon, and forgotten soon under a roof.)
		if (bNow != Life.bWet && !Life.bOrders && !Life.bDuty) { Life.For = FMath::Min(Life.For, 1.+4.*Life.Roll()); }
		Life.bWet = bNow;
	}

	// Something comes down or goes up: a head turns, a hand goes over the eyes.
	Life.SkyWait -= Dt;
	if (Life.SkyWait <= 0.)
	{
		Life.SkyWait = .8+.8*Life.Roll();
		FVector There;
		if (At == EWhere::Stand && !bAlarm && !bCompany && !bLoaded && !Life.bOrders && !Life.bDuty && !Life.bInCompany && FSpaceDailyLife::SeenCm(Who) < 6000. && Life.Routine.Act() != EAct::WatchSky && ShipOver(Who, There))
		{
			const FVector Way = There-Who.Feet();
			const double High = Way.GetSafeNormal().Dot(Who.Up), Ahead = FVector::VectorPlaneProject(Way, Who.Up).GetSafeNormal().Dot(Who.Facing);
			// (Only what they need not turn right round for.)
			if (High > .14 && High < .85 && Ahead > .55) { if (Life.Roll() < .6) { Life.Once(EAct::WatchSky, 4.+5.*Life.Roll()); } Life.SkyWait = 30.+50.*Life.Roll(); }
		}
	}

	// Nobody leaves without what they brought, and nobody leaves with what was brought to them.
	static const bool bPriorLeave = FParse::Param(FCommandLine::Get(), TEXT("PriorLeave"));
	Life.Rose = Who.Sitting > .5 ? 0. : Life.Rose+Dt;
	static const bool bPriorBagDown = FParse::Param(FCommandLine::Get(), TEXT("PriorBagDown"));
	if (!bPriorLeave && !Life.bOrders && !Life.bDuty)
	{
		const FShown& Has = Life.Routine.Now();
		const bool bFree = !bAlarm && !bCompany && !bUnseen && (At == EWhere::Walk || At == EWhere::Stand || At == EWhere::Chat);
		const bool bStands = (Has.Act == EAct::RestBag || Has.Act == EAct::RestToolbox) && !HasBulky(Has);
		// On its way to the ground or up from it: nobody walks off in the middle of that. (Two steps on, the hand was still to go to
		// the place beside the foot where they had been, behind their back.)
		static const bool bPriorLowering = FParse::Param(FCommandLine::Get(), TEXT("PriorLowering"));
		if (!bPriorLowering && bFree && (Has.Act == EAct::RestBag || Has.Act == EAct::RestToolbox) && HasBulky(Has) && !Life.Routine.Holds() && !Life.Routine.Stopping())
		{
			Who.Pause = FMath::Max(Who.Pause, .4); Life.For = FMath::Max(Life.For, 2.);
		}
		// (About to set off: it is taken up before the first step, not after the third.)
		const bool bOff = !bPriorLowering && bStands && !Who.bThere && !Who.Way.IsEmpty() && !Who.IsArrivedAtSmartSlot() && Who.Pause <= 1.5*Dt;
		if (!bFree || (bLoaded && !bPriorBagDown)) { Life.Fetching = 0; } // (with a load in their arms it waits where it stands)
		else if (!Life.Fetching && !HasBulky(Has) && (At == EWhere::Walk || (At == EWhere::Stand && Life.Rose < 3.) || bOff) && (bStands || Life.Dropped(Who) != INDEX_NONE)) { Life.Fetching = 1; Life.FetchFor = 0.; }
		if (Life.Fetching) { Now.bStop = Life.Fetch(Who, Dt); }
		if (!bAlarm && At == EWhere::Walk && Life.bWork && !StillHeld(Life.Routine.Act()) && (OfTheHouse(Has.Item[0]) || OfTheHouse(Has.Item[1])))
		{
			// A glass still in the hand: they stay until it stands again.
			Who.Pause = FMath::Max(Who.Pause, .35); Life.For = 0.; Now.bStop = true;
		}
	}
	if (bLoaded && !Life.Routine.Idle())
	{
		// A bag goes along to the load, and is stood down beside the foot before both hands go to it.
		const FShown& Has = Life.Routine.Now();
		const EItem Bag = Has.Item[1] == EItem::Bag || Has.Item[1] == EItem::Toolbox ? Has.Item[1] : Has.Item[0] == EItem::Bag || Has.Item[0] == EItem::Toolbox ? Has.Item[0] : EItem::None;
		const bool bOne = !bPriorBagDown && Bag != EItem::None && Has.Item[0] != Has.Item[1] && !Life.Routine.Stopping();
		const bool bPutting = Has.Act == EAct::RestBag || Has.Act == EAct::RestToolbox;
		Now.bStop = true;
		if (bOne && Life.Errand->Coming()) { Now.bStop = false; Life.For = FMath::Max(Life.For, 2.); }
		else if (bOne && Life.Errand->Facing())
		{
			if (!bPutting && Life.Routine.Holds()) { Life.Start(RestOf(Bag), false, true); }
			if (bPutting) { Life.Routine.Hasten(); }
			Now.bStop = false; Life.For = FMath::Max(Life.For, 2.);
		}
	}
	// (One in a queue held an elbow for forty seconds and then clasped their hands for seventy-five: a doll. Nobody keeps still who waits.)
	static const bool bPriorWaits = FParse::Param(FCommandLine::Get(), TEXT("PriorWaits"));
	const bool bQueues = !bPriorWaits && At == EWhere::Stand && !bAlarm && !Life.bOrders && !Life.bDuty && Who.GetWorld() && Who.GetWorld()->GetTimeSeconds() < Life.InLineTill;
	if (bQueues && Life.For > 13.) { Life.For = 4.+8.*Life.Roll(); }
	if (Life.Routine.Idle() && !bLoaded && !Life.Fetching && !Life.bDuty && !bAlarm && !bCompany && At != EWhere::None && Life.Settled > (At == EWhere::Walk || At == EWhere::Watch ? .1 : .35))
	{
		Life.Wait -= Dt; Life.Still = FMath::Max(0., Life.Still-Dt);
		const bool bLeaving = At == EWhere::Table && Who.BenchVisit && Who.SmartDwellLeft < 12. && !Life.bOrders;
		if ((Life.Wait <= 0. || (bUnseen && !Life.bOrders) || At == EWhere::Watch) && !bLeaving && Life.Still <= 0. && Life.InPlace(Who, At, Dt))
		{
			EWhere Here = At;
			if (!Life.bOrders)
			{
				const bool bFound = Life.Survey(Who, At);
				if (At == EWhere::Table && !bFound) { Here = EWhere::Bench; }
				else if (At == EWhere::Stand && bFound && TradeOf(Who.RawRole) == Worker) { Here = EWhere::Panel; }
				else if (At == EWhere::View && bFound && Life.Roll() < .7) { Here = EWhere::Rail; }
				// (A stall whose counter cannot be felt: they look the goods over, or wait, and keep their hands to themselves. They
				// used to stand there with both hands on a board that was not there, for as long as they stayed.)
				Life.bNoBoard = (At == EWhere::Counter || At == EWhere::Staff) && !bFound;
				// (-WaitTrace: a hand was held out for a minute where the plan has no counter. Whose place it is, and how high the board they found.)
				static const bool bTellBoard = FParse::Param(FCommandLine::Get(), TEXT("WaitTrace"));
				if (bTellBoard && bFound && (At == EWhere::Counter || At == EWhere::Staff) && Life.Base.IsValid())
				{
					const FString* Kind = Who.Site && Who.Site->Patrons() ? Who.Site->Patrons()->KindAt(Who.GetActiveSmartClaim().SlotId) : nullptr;
					const FVector Board = (Life.WorkLocal*Life.Base->GetComponentTransform()).GetLocation()-Who.FloorAt;
					UE_LOG(LogTemp, Display, TEXT("[board] %u at %s of %s: a board %.0f cm high, %.0f cm ahead"), Who.GetUniqueID(), Kind ? **Kind : TEXT("a place the plan does not know"), *Who.GetActiveSmartClaim().PartId, Board.Dot(Who.Up), Board.Dot(Who.Facing));
				}
				if (Life.bNoBoard) { Here = At == EWhere::Counter ? EWhere::Shop : EWhere::Stand; }
			}
			EAct Next = EAct::None;
			bool bBegin = true;
			if (Life.bOrders)
			{
				if (Life.Orders.IsEmpty()) { bBegin = false; }
				else
				{
					Next = Life.Orders[Life.Order%Life.Orders.Num()];
					const FAct& Plan = ActOf(Next);
					bBegin = Suits(Plan, PostureAt(At, At == EWhere::Walk)) && SpaceDailyProps::Ready(Plan.R) && SpaceDailyProps::Ready(Plan.L) && SpaceDailyProps::Ready(Plan.Second);
					if (bBegin) { ++Life.Order; }
				}
			}
			else if (bUnseen && At == EWhere::Walk && FSpaceCarryErrand::Haul(Who, Life.Roll()*(Life.SinceShop < 90. ? .14 : 1.), Life.Roll())) { bBegin = false; Life.Wait = 1.; } // (from a shop, one in three comes away with something)
			else { Next = Life.Choose(Who, Here, bUnseen); }
			if (bBegin && Next != EAct::None)
			{
				Life.ClearUp(Who, false);
				Life.Start(Next, !bUnseen, false);
				if (Next == EAct::HandOver) { if (FSpaceDailyLife* Other = Life.Buyer(Who)) { Other->Expects = 6.; } }
				if (bUnseen && !Life.bOrders) { Life.Routine.Settled(); }
				Life.For = Life.bOrders ? Life.Each : At == EWhere::Walk ? 25.+50.*Life.Roll() : At == EWhere::Watch ? 40.+70.*Life.Roll() : At == EWhere::Table || At == EWhere::Staff ? 24.+36.*Life.Roll() : 14.+24.*Life.Roll();
				Life.Last[2] = Life.Last[1]; Life.Last[1] = Life.Last[0]; Life.Last[0] = Next;
				Life.Wait = Life.bOrders ? .15 : At == EWhere::Watch ? .1 : .3+3.2*FMath::Square(Life.Roll());
			}
			else if (bBegin && At == EWhere::Chat && SpaceTalkMoves::On()) { Life.Wait = 9.+14.*Life.Roll(); Life.Routine = {}; } // (two or three turns of the talk)
			else if (bBegin) { Life.Wait = At == EWhere::Walk ? FSpaceTownsfolk::Strolls() ? 25.+40.*Life.Roll() : 14.+20.*Life.Roll() : 2.+4.*Life.Roll(); Life.Routine = {}; }
			else { Life.Wait = .2; }
		}
	}
	if (Life.bDuty && !bAlarm && At != EWhere::None) { Now.bStop = Life.Serve(Who, Dt); }
	if (StillHeld(Life.Routine.Act()) && !bAlarm && PostureAt(At, false) != Seated) { Now.bStop = false; }
	const bool bHeld = Life.Routine.Act() == EAct::HandOver && (Life.Routine.Now().Item[0] == EItem::Glass || Life.Routine.Now().Item[1] == EItem::Glass);
	Life.Routine.Advance(Dt, Now);
	if (bHeld && Life.Routine.Act() == EAct::HandOver && !Now.bStop && !Now.bHurry && Life.Routine.Now().Item[0] == EItem::None && Life.Routine.Now().Item[1] == EItem::None)
	{
		// Theirs now: the glass goes on across the counter to where they will take it up.
		FSpaceDailyLife* Other = Life.Buyer(Who);
		const int32 Index = Life.Things.IndexOfByPredicate([](const FThing& T) { return T.Item == EItem::Glass && T.At < 2; });
		if (Other && Other->bWork && Index != INDEX_NONE)
		{
			FThing Glass = Life.Things[Index];
			Life.Things.RemoveAtSwap(Index);
			Other->Start(EAct::BarDrink, false, false);
			Glass.Side = Other->Routine.Now().Mirrored ? 0 : 1; Glass.Slides = .55;
			Other->Things.Insert(Glass, 0);
			Other->Expects = 0.; Other->For = 24.+30.*Other->Roll();
			Other->Last[2] = Other->Last[1]; Other->Last[1] = Other->Last[0]; Other->Last[0] = EAct::BarDrink;
		}
		Life.For = FMath::Min(Life.For, 3.+3.*Life.Roll());
	}

	Life.See(Who, At, Speed);
	Life.Out->Shown = Life.Routine.Now();
	// (Looking about is done along the street and not at the roofs, and a ship coming down is seen under the hand with the head half as far back. -EyesLevel, until a film has shown it better.)
	static const bool bEyesLevel = FParse::Param(FCommandLine::Get(), TEXT("EyesLevel"));
	if (double& Nod = Life.Out->Shown.Body.Nod; bEyesLevel && Nod < 0.) { Nod *= Life.Out->Shown.Act == EAct::LookAround ? .25 : Life.Out->Shown.Act == EAct::WatchSky ? .47 : 1.; }
	if (Life.Hat < 0 && Who.HasAppearance())
	{
		Life.Hat = 0;
		TInlineComponentArray<UStaticMeshComponent*> Worn(&Who);
		for (const UStaticMeshComponent* Part : Worn) { if (Part && Part->ComponentHasTag(TEXT("Headwear")) && Part->GetStaticMesh() && Part->GetStaticMesh()->GetName().EndsWith(TEXT("brim"))) { Life.Hat = 1; } }
	}
	if (Life.Out->Shown.Act == EAct::PointWay && !Life.Yonder.IsZero())
	{
		// Out to where it is: what the arm cannot reach round to, the shoulders and the head take up.
		FShown& Now2 = Life.Out->Shown;
		const FVector To = Who.GetActorTransform().InverseTransformVectorNoScale(Life.Yonder-Who.GetActorLocation());
		const int Arm = Now2.Mirrored ? 0 : 1;
		const double Sign = Arm ? 1. : -1., Asked = FMath::Atan2(To.Y, To.X)*Sign, Has = .35;
		const bool bOut = Life.Routine.StepIndex() == 0 || Life.Routine.StepIndex() == 2;
		Life.Swing = FMath::FInterpTo(Life.Swing, bOut ? FMath::Clamp(Asked, -.2, 1.75)-Has : 0., Dt, 4.5);
		const double Round = Sign*FMath::Clamp(Life.Swing, -.5, .75), C = FMath::Cos(Round), S = FMath::Sin(Round);
		for (FHand* End : {&Now2.Hand[Arm].From, &Now2.Hand[Arm].To}) for (SpaceDaily::FVec* V : {&End->At, &End->Finger, &End->Palm, &End->Pole}) { const double X = V->X, Y = V->Y; V->X = X*C+Y*S; V->Y = Y*C-X*S; }
		const double Rest = Sign*FMath::Clamp(Life.Swing-.75, 0., .7);
		Now2.Body.Turn += Rest*.7; Now2.Body.Glance += Rest*.3+Sign*FMath::Max(0., Life.Swing)*.4;
	}
	if (OnLedge(Life.Out->Shown.Act))
	{
		// As far down as the edge is, and the less so the straighter the back.
		FBody& Body = Life.Out->Shown.Body;
		Body.Lean += .30*(1.-Life.Low)*FMath::Clamp(Body.Stoop, 0., 1.); Body.Stoop *= Life.Low;
	}
	if (bQueues)
	{
		if ((Life.LineIn -= Dt) <= 0.)
		{
			Life.LineIn = 1.4+4.2*Life.Roll();
			Life.LineLook = Life.Roll() < .4 ? 0. : (Life.Roll() < .5 ? -1. : 1.)*(.28+.6*Life.Roll());
			if (Life.Roll() < .45) { Life.LineLean = -.05+.10*Life.Roll(); }
		}
		if (Life.Heed == 0.) { Life.Heed = Life.LineLook; }
	}
	Life.LineSide = FMath::FInterpTo(Life.LineSide, bQueues ? Life.LineLean : 0., Dt, 1.5);
	if (FMath::Abs(Life.LineSide) > .001) { Life.Out->Shown.Body.Side += Life.LineSide; Life.Out->Shown.Body.Tilt -= .6*Life.LineSide; }
	// (Only one look at a time: where the mind turns the head already, theirs on top of it put the face over the shoulder. Its word is from the frame before.)
	static const bool bPriorTwoLooks = FParse::Param(FCommandLine::Get(), TEXT("PriorTwoLooks"));
	if (!bPriorTwoLooks && (Pose.Bridge.bHasLookAtTarget || Pose.Bridge.Attention > .01f)) { Life.Heed = 0.; }
	Life.Heeding = FMath::FInterpTo(Life.Heeding, Life.Heed, Dt, 5.);
	Life.Heed = 0.;
	if (FMath::Abs(Life.Heeding) > .001) { double& Glance = Life.Out->Shown.Body.Glance; Glance = FMath::Clamp(Glance*(1.-FMath::Min(1., FMath::Abs(Life.Heeding)*2.))+Life.Heeding, -1., 1.); }
	if (GoesRound(Who)) { Life.Out->Shown.Body.Turn += .55*Life.Passing.Shoulder; } // (no room: one shoulder first)
	if (Life.Nodding > 0.)
	{
		// (Up a little, down, and back: over whatever they are at.)
		Life.Nodding = FMath::Max(0., Life.Nodding-Dt);
		const double T = 1.-Life.Nodding/.85;
		Life.Out->Shown.Body.Nod += T < .22 ? -.08*FMath::Sin(PI*T/.22) : .30*FMath::Sin(PI*(T-.22)/.78);
	}
	if (Life.Hat > 0 && Life.Nodding <= 0. && Life.Out->Shown.Act != EAct::NodTo && Life.Out->Shown.Act != EAct::NodHand) // (a nod is a nod in a hat too)
	{
		// Under a broad brim a bowed head has no face: they look down with their eyes, and out from under it.
		FBody& Body = Life.Out->Shown.Body;
		if (Body.Nod > .10) { Body.Nod = .10+.35*(Body.Nod-.10); }
	}
	for (int32 I = 0; I < 3; ++I) { Life.Out->Places[I] = Life.Routine.Place(I); }
	Life.Out->bWork = Life.bWork && At != EWhere::Floor;
	Life.Out->bUpOrDown = Who.BenchVisit && Who.IsArrivedAtSmartSlot() && !Who.BenchVisit->Seated();
	static const bool bPriorGround = FParse::Param(FCommandLine::Get(), TEXT("PriorGroundTop"));
	if (At != EWhere::Floor || bPriorGround) { Life.GroundFor = EAct::None; Life.Out->GroundTop = -1.; }
	else if (Life.GroundFor != Life.Routine.Act() && Life.Routine.Act() != EAct::None)
	{
		// Once for each job: what the tools come down on, as far ahead as the hands work.
		Life.GroundFor = Life.Routine.Act();
		double Top = 0.;
		FVector Under;
		if (Life.bOrders && Life.bWork) { Top = FVector::DotProduct((Life.Base.IsValid() ? Life.WorkLocal*Life.Base->GetComponentTransform() : Life.WorkLocal).GetLocation()-Who.FloorAt, Who.Up); }
		else if (Who.FloorUnder(Who.FloorAt+Who.Facing*40.+Who.Up*30., Under)) { Top = FVector::DotProduct(Under-Who.FloorAt, Who.Up); }
		// (A drop or a wall there is nothing to work on: then it is the ground they are on.)
		Life.Out->GroundTop = Top < -3. || Top > 30. ? 0. : FMath::Max(0., Top);
	}
	Life.Out->Work = Life.Base.IsValid() ? Life.WorkLocal*Life.Base->GetComponentTransform() : Life.WorkLocal;
	Life.Out->SeatHeightCm = 0.;
	static const bool bPriorSeat = FParse::Param(FCommandLine::Get(), TEXT("PriorPlainSeat"));
	if (!bPriorSeat && (!Who.bIsMetaHumanBody || Who.HasDistantBody()) && Who.IsArrivedAtSmartSlot() && Who.GetActiveSmartClaim().bHasSeatHip && Who.Sitting > .5)
	{
		Life.Out->SeatHeightCm = FMath::Clamp(FVector::DotProduct(Who.GetActiveSmartClaim().SeatHipWorldCm-Who.FloorAt, Who.Up), 20., 85.);
	}
	if (Life.Errand && !Life.Errand->Over()) { Life.Errand->Show(Who, *Life.Out, Dt); }
	else
	{
		if (Life.Errand && !bAlarm && !bCompany)
		{
			// It is off their hands: the dust goes too, or the ache.
			const SpaceCarry::FLoad& Was = SpaceCarry::LoadOf(Life.Errand->What());
			const double Pick = Life.Roll(), Heavy = FMath::Clamp((Was.Mass-6.)/18., 0., 1.);
			if (Pick < .30+.12*Heavy) { Life.Once(EAct::DustHands, 1.9); }
			else if (Pick < .42+.36*Heavy) { Life.Once(Life.Roll() < .5 ? EAct::WipeBrow : EAct::RollShoulder, 3.6); }
		}
		Life.Out->Carry = {}; Life.Out->LoadPart = nullptr; Life.Errand.Reset();
	}
	static const bool bPriorBusy = FParse::Param(FCommandLine::Get(), TEXT("PriorBusy"));
	Life.Out->bUpright = Life.Routine.bUpright;
	Life.Out->bBusy = !bPriorBusy && ((Life.Errand && !Life.Errand->Waits()) || !Life.Routine.Idle() || Life.Fetching || Life.bResting);
	Pose.Daily = Life.Out;
	const bool bAway = !Life.bDuty && At == EWhere::Walk && Speed > 30. && (OfTheHouse(Life.Out->Shown.Item[0]) || OfTheHouse(Life.Out->Shown.Item[1]));
	if (bAway && Life.Astray < .4 && Life.Astray+Dt >= .4) { UE_LOG(LogTemp, Warning, TEXT("[daily] %s walks off with something of the house (%s)"), *Who.GetName(), ANSI_TO_TCHAR(ActOf(Life.Act()).Words)); }
	Life.Astray = bAway ? Life.Astray+Dt : 0.;
	Life.Carry(Who, Dt);

	// Cups, bowls, cloths and pads are taken up and put down here, not worn like a glove from door to door.
	// (Not the tool of a bench or a desk with work of its own.)
	const bool bOwnTool = Who.Berth || Who.OnDayTrip() || (At == EWhere::None && Who.IsArrivedAtSmartSlot() && !Who.GetActiveSmartClaim().bHasSeatHip);
	if ((!bOwnTool || bWorn) && !Held.IsNone() && !Holding.StartsWith(TEXT("weapon"))) { Held = NAME_None; }
	return Life.Out->Shown.Item[1] == EItem::Gun && Life.Out->Shown.On() && !bAlarm;
}

/** On their feet with something from the table in the hand: a pad or a roll goes on as it does standing, and then into the pocket; a mug
 *  whose table is within reach is stood there (Lands), and any other stays in the hand. */
bool FSpaceDailyLife::CupToSeat()
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorCupToSeat"));
	return bOn;
}

bool FSpaceDailyLife::TakesAlong(const ASpaceNpc& Who)
{
	const FThing* Has = Things.FindByPredicate([](const FThing& T) { return T.At < 2 && T.Part.IsValid(); });
	if (!Has) { return false; }
	EAct To = EAct::None;
	switch (Has->Item)
	{
	case EItem::Pad: To = EAct::ReadPad; break;
	case EItem::Flask: To = EAct::SipFlask; break;
	case EItem::Roll: To = EAct::EatRoll; break;
	case EItem::Mug: To = EAct::HoldMug; break;
	case EItem::Glass: To = EAct::HoldGlass; break;
	case EItem::Tea: To = EAct::HoldTea; break;
	default: return false;
	}
	if (StillHeld(To) && bWork && Base.IsValid() && FVector::DistSquared((WorkLocal*Base->GetComponentTransform()).GetLocation(), Has->Part->GetComponentLocation()) < FMath::Square(60.)) { return false; }
	Start(To, false, true);
	For = StillHeld(To) ? 600. : 1.5+2.*Roll();
	return true;
}

bool FSpaceDailyLife::Lands(FThing& Thing) const
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLeave"));
	USceneComponent* Part = Thing.Part.Get();
	if (bPrior || !Part || !bWork || !Base.IsValid() || !OfTheHouse(Thing.Item)) { return false; }
	const FTransform Work = WorkLocal*Base->GetComponentTransform();
	const FVec Home = FMath::Abs(Thing.Home.X)+FMath::Abs(Thing.Home.Y) > .5 ? Thing.Home : FVec{Thing.Side ? 13. : -13., 5., 0.};
	// (The pan goes back on the fire, which is not as low as the counter.)
	const double High = Thing.Item == EItem::Pan ? FMath::Max(Home.Z, 4.7) : Flat(Thing.Item) ? 1.1 : 0.;
	const FVector Spot = Work.TransformPosition(Flat(Thing.Item) ? FVector(6., Thing.Side ? 21. : -21., High) : FVector(Home.Y, Home.X, High)), Up = Work.GetUnitAxis(EAxis::Z);
	if (FVector::DistSquared(Spot, Part->GetComponentLocation()) > FMath::Square(75.)) { return false; }
	Part->AttachToComponent(Base.Get(), FAttachmentTransformRules::KeepWorldTransform);
	const FVector Front = FVector::VectorPlaneProject(Part->GetComponentQuat().GetAxisX(), Up).GetSafeNormal(UE_SMALL_NUMBER, Work.GetUnitAxis(EAxis::X));
	Thing.Goes = Base->GetComponentTransform().InverseTransformPosition(Spot);
	Thing.Lies = Base->GetComponentQuat().Inverse()*Resting(Thing.Item, Up, Front, Work.GetUnitAxis(EAxis::X));
	Thing.At = 9; Thing.Since = 0.; Thing.Slides = .38;
	return true;
}

void FSpaceDailyLife::ClearUp(const ASpaceNpc& Who, const bool bAll)
{
	const APlayerController* Eyes = Who.GetWorld() ? Who.GetWorld()->GetFirstPlayerController() : nullptr;
	FVector Eye = FVector::ZeroVector; FRotator Way;
	if (Eyes) { Eyes->GetPlayerViewPoint(Eye, Way); }
	for (int32 I = Left.Num()-1; I >= 0; --I)
	{
		USceneComponent* Part = Left[I].Part.Get();
		// Somebody else clears the table, when nobody looks.
		const bool bLooked = Part && Eyes && FVector::DotProduct((Part->GetComponentLocation()-Eye).GetSafeNormal(), Way.Vector()) > .3 && FVector::DistSquared(Part->GetComponentLocation(), Eye) < FMath::Square(3500.);
		if (Part && !bAll && (bLooked || (Left[I].bLaid && Left[I].At == 9))) { continue; }
		if (Part) { SpaceDailyProps::Remove(Part); }
		Left.RemoveAtSwap(I);
	}
}

void FSpaceDailyLife::Carry(ASpaceNpc& Who, const double Dt)
{
	// (Where these stand is their own job's place, not a load's that they are turning to.)
	const FTransform Job = !bWork ? Out->Work : Base.IsValid() ? WorkLocal*Base->GetComponentTransform() : WorkLocal;
	const auto Felt = [&](FThing& T) { if (!T.bFelt && Who.GetWorld() && FSpaceDailyLife::SeenCm(Who) < 3000.) { T.bFelt = true; SpaceDailySets::Check(*Who.GetWorld(), T.Part->GetComponentLocation(), Who.Up, &Who, Who.GetName()+TEXT(": ")+ANSI_TO_TCHAR(ActOf(Routine.Act()).Words)); } };
	const FShown& Now = Out->Shown;
	const bool bShown = Who.HasAppearance() && Who.Body && Now.Act != EAct::None;
	struct FWant { EItem Item; int32 At, Side; };
	TArray<FWant, TInlineAllocator<5>> Wants;
	if (bShown)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			if (Now.Item[Side] != EItem::None && Now.Item[Side] != EItem::Gun) { Wants.Add({Now.Item[Side], Side, Side}); }
		}
		for (int32 I = 0; I < 3; ++I) { if (Now.Placed[I] != EItem::None) { Wants.Add({Now.Placed[I], 2+I, FMath::Min(I, 1)}); } }
	}
	TArray<FThing> Kept;
	for (const FWant& Want : Wants)
	{
		int32 Found = Things.IndexOfByPredicate([&](const FThing& T) { return T.Item == Want.Item && T.At == Want.At; });
		if (Found == INDEX_NONE) { Found = Things.IndexOfByPredicate([&](const FThing& T) { return T.Item == Want.Item && T.Side == Want.Side; }); }
		if (Found == INDEX_NONE) { Found = Things.IndexOfByPredicate([&](const FThing& T) { return T.Item == Want.Item; }); }
		// (What stands ready there goes before the tray they have only just put down beside it.)
		const int32 Laid = Now.Act == EAct::TrayTake || Now.Act == EAct::PlateTake ? Left.IndexOfByPredicate([&](const FThing& T) { return T.bLaid && T.Item == Want.Item && T.Side == Want.Side && T.Part.IsValid(); }) : INDEX_NONE;
		if (Laid != INDEX_NONE && (Found == INDEX_NONE || !Things[Found].bLaid)) { Found = INDEX_NONE; }
		FThing Thing;
		if (Found != INDEX_NONE) { Thing = Things[Found]; Things.RemoveAtSwap(Found); }
		else
		{
			// One they left there themself does as well as a new one.
			const int32 Old = Laid != INDEX_NONE ? Laid : Left.IndexOfByPredicate([&](const FThing& T) { return T.Item == Want.Item && T.Part.IsValid() && FVector::DistSquared(T.Part->GetComponentLocation(), Who.FloorAt) < FMath::Square(230.); });
			if (Want.At == 4)
			{
				// (One thing at a time stands in the middle of the counter.)
				for (int32 I = Left.Num()-1; I >= 0; --I) { if (I != Old && (Left[I].Item == EItem::Slab || Left[I].Item == EItem::Hob || Left[I].Item == EItem::Pan)) { if (USceneComponent* Was = Left[I].Part.Get()) { SpaceDailyProps::Remove(Was); } Left[I].Part = nullptr; } }
			}
			if (Old != INDEX_NONE) { Thing = Left[Old]; Left.RemoveAtSwap(Old); }
			else
			{
				Thing.Item = Want.Item; Thing.At = INDEX_NONE;
				Thing.Part = SpaceDailyProps::Make(Want.Item, Who, Who.AppearanceSeed+static_cast<uint32>(Want.Item)*31u+static_cast<uint32>(Want.Side)*5u);
			}
		}
		USceneComponent* Part = Thing.Part.Get();
		if (!Part) { continue; }
		if (Want.At < 2)
		{
			const FName Bone = Want.At ? FName(TEXT("hand_r")) : FName(TEXT("hand_l"));
			const FTransform Right = SpaceDailyProps::InHand(Want.Item, Want.At == 1);
			if (Thing.At == 1-Want.At && StandsOnFloor(Want.Item) && Part->GetAttachParent() == Who.Body)
			{
				// Out of the other hand, on the same handle: it hangs as it hung, and slides the last of the way into this one.
				Part->AttachToComponent(Who.Body, FAttachmentTransformRules::KeepWorldTransform, Bone);
				Thing.Over = .6; Thing.At = Want.At;
			}
			if (Thing.Over > 0.)
			{
				Thing.Over -= Dt;
				const FTransform Is = Part->GetRelativeTransform();
				const FQuat Half = Right.GetRotation()*FQuat(FVector::UpVector, UE_DOUBLE_PI);
				const FQuat Way = FMath::Abs(Is.GetRotation()|Half) > FMath::Abs(Is.GetRotation()|Right.GetRotation()) ? Half : Right.GetRotation();
				const double In = Thing.Over <= 0. ? 1. : FMath::Min(1., Dt*7.);
				Part->SetRelativeLocationAndRotation(FMath::Lerp(Is.GetLocation(), Right.GetLocation(), In), FQuat::Slerp(Is.GetRotation(), Way, In));
			}
			else if (Thing.At != Want.At || Part->GetAttachParent() != Who.Body)
			{
				Part->AttachToComponent(Who.Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Bone);
				Part->SetRelativeTransform(Right);
				Thing.Hang.bFresh = true;
			}
			// (It swings from the hand; while it goes from one into the other, not, and after that from a hang.)
			if (StandsOnFloor(Want.Item) && Want.Item != EItem::Crate)
			{
				if (Thing.Over > 0.) { Thing.Hang.bFresh = true; }
				else { SpaceBodySwing::Hangs(Who, *Part, Right, Thing.Hang, SpaceDaily::GripOf(Want.Item).At.X, Dt); }
			}
			Thing.Slides = .12; Thing.Home = Out->Places[Want.At];
			if (Thing.Item == EItem::Bottle) { const FVec& Glass = Out->Places[1-Want.At]; SpaceDailyProps::Stream(Part, Now.Flow*Now.Weight, Job.TransformPosition(FVector(Glass.Y, Glass.X, 13.5)), Job.GetUnitAxis(EAxis::Z)); }
		}
		else
		{
			const FVec& P = Out->Places[Want.At-2];
			const FVector Spot = Job.TransformPosition(FVector(P.Y, P.X, P.Z));
			if (Thing.At != Want.At)
			{
				// Out of the hand: it stands the way round it was put down. Otherwise any way round will do.
				const FQuat Now_ = Thing.At == INDEX_NONE ? Job.GetRotation()*FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI) : Part->GetComponentQuat();
				const FVector Up = Job.GetUnitAxis(EAxis::Z), Front = FVector::VectorPlaneProject(Now_.GetAxisX(), Up).GetSafeNormal(UE_SMALL_NUMBER, Job.GetUnitAxis(EAxis::X));
				Thing.Lies = Job.GetRotation().Inverse()*Resting(Thing.Item, Up, Front, Job.GetUnitAxis(EAxis::X));
				Part->AttachToComponent(Base.IsValid() ? Base.Get() : Who.GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
				Thing.Since = 0.;
			}
			// (Down for good: their next job began while they were still straightening up, and both plates went over to it with them. -PriorPlates)
			static const bool bPriorPlates = FParse::Param(FCommandLine::Get(), TEXT("PriorPlates"));
			if (!bPriorPlates && Thing.At == Want.At && Thing.Since > Thing.Slides && FVector::DistSquared(Part->GetComponentLocation(), Spot) > 40.*40.) { Kept.Add(Thing); continue; }
			// (A last hair's breadth, from where the hand left it to where it stands.)
			Thing.Since += Dt;
			const double In = Thing.At == INDEX_NONE ? 1. : FMath::SmoothStep(0., Thing.Slides, Thing.Since);
			if (In < 1.) { Thing.bFelt = false; }
			Part->SetWorldLocationAndRotation(FMath::Lerp(Part->GetComponentLocation(), Spot, In), FQuat::Slerp(Part->GetComponentQuat(), Job.GetRotation()*Thing.Lies, In));
			if (In >= 1. && Thing.At == Want.At) { Felt(Thing); }
		}
		Thing.At = Want.At; Thing.Side = Want.Side;
		if (Want.At < 2) { Thing.bLaid = false; }
		if (Thing.Item == EItem::Tray)
		{
			const bool bFull = Now.Act == EAct::TrayCarry || Now.Act == EAct::TrayHigh || (Now.Act == EAct::TrayTake && (Want.At < 2 || Thing.bLaid));
			const bool bTaken = Now.Item[1] != EItem::None || Now.Placed[1] != EItem::None;
			SpaceDailyProps::Load(Part, bFull || (Now.Act == EAct::TraySet && !bTaken), bFull || Now.Act == EAct::TraySet || (Now.Act == EAct::TraySetBowl && !bTaken));
		}
		if (Thing.Item == EItem::Torch || Thing.Item == EItem::Lamp || Thing.Item == EItem::Grinder)
		{
			const EDo Do = Routine.Doing();
			SpaceDailyProps::Shine(Part, Thing.Item, Want.At < 2 && Now.Weight > .9 && (Thing.Item == EItem::Lamp || Do == EDo::Weld || Do == EDo::Grind), Clock);
		}
		Kept.Add(Thing);
	}
	for (FThing& Thing : Things)
	{
		USceneComponent* Part = Thing.Part.Get();
		if (!Part) { continue; }
		if (Thing.Item == EItem::Bottle) { SpaceDailyProps::Stream(Part, 0., FVector::ZeroVector, Who.Up); }
		if (Thing.At >= 2) { Left.Add(Thing); }
		else if (Who.HasAppearance() && Lands(Thing)) { Left.Add(Thing); }
		else if (Who.HasAppearance() && FSpaceDailyLife::SeenCm(Who) < 4200. && LetFall(Who, Thing)) { Left.Add(Thing); }
		else if (StandsOnFloor(Thing.Item) && Who.HasAppearance() && FSpaceDailyLife::SeenCm(Who) < 4200.) { SetDown(Who, Thing); if (Thing.At == 9) { Left.Add(Thing); } else { SpaceDailyProps::Remove(Part); } }
		else { SpaceDailyProps::Remove(Part); }
	}
	Things = MoveTemp(Kept);
	for (FThing& Thing : Left)
	{
		USceneComponent* Part = Thing.Part.Get();
		if (!Part || Thing.At != 9 || Thing.Since >= Thing.Slides) { continue; }
		Thing.Since += Dt;
		if (Thing.bFalls)
		{
			// (Level at an even pace, down ever faster.)
			const double T = FMath::Min(1., Thing.Since/Thing.Slides);
			const FVector Up = Part->GetAttachParent() ? Part->GetAttachParent()->GetComponentTransform().InverseTransformVectorNoScale(Who.Up) : Who.Up, Way = Thing.Goes-Thing.Was;
			Part->SetRelativeLocationAndRotation(Thing.Was+FVector::VectorPlaneProject(Way, Up)*T+Up*(Way.Dot(Up)*T*T), FQuat::Slerp(Thing.Held, Thing.Lies, T));
			continue;
		}
		const double In = FMath::SmoothStep(0., Thing.Slides, Thing.Since);
		Part->SetRelativeLocationAndRotation(FMath::Lerp(Part->GetRelativeLocation(), Thing.Goes, In), FQuat::Slerp(Part->GetRelativeRotation().Quaternion(), Thing.Lies, In));
		Thing.bFelt = false;
		if (Thing.Since >= Thing.Slides) { Felt(Thing); }
	}
	if (FMath::FloorToInt32(Clock) != FMath::FloorToInt32(Clock-Dt)) { ClearUp(Who, !Who.HasAppearance()); }
}
