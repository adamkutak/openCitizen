// The pages of the game's menu: what a port offers (market, jobs, shipyard, crew, the faction
// that owns it), the pilot's own books (ship, pack, hold, jobs, crew, standing), and the pages
// that go with people: a word with someone, and passing things between two inventories.
//
// Every page is a function that fills in rows from the state of the game; FSpaceMenu draws
// them and asks again after every choice.

#include "SpaceProps.h"
#include "SpaceGameMode.h"
#include "SpaceLog.h"
#include "EngineUtils.h"
#include "SpaceOptions.h"

#include "SpaceCharacter.h"
#include "SpacePaint.h"
#include "SpaceShip.h"
#include "SpaceSite.h"
#include "SpaceHudArt.h"
#include "SpaceUi.h"

namespace
{
	/** A ship's name without the number of its model: nobody sells three makes of one ship side by side. */
	FString Marque(const FSpaceShipClass& Kind)
	{
		FString Name = Kind.Name;
		if (!Name.RemoveFromEnd(TEXT(" V7"))) { Name.RemoveFromEnd(TEXT(" V6")); }
		return Name;
	}

	/** An older make of a ship whose newest is also built. */
	bool Superseded(const FSpaceShipClass& Kind)
	{
		FString Base = Kind.Id;
		if (Base.EndsWith(TEXT("_v7"))) { return false; }
		Base.RemoveFromEnd(TEXT("_v6"));
		return SpaceShips::Has(*(Base + TEXT("_v7")));
	}

	using namespace SpaceUi;
	const FLinearColor& Dim = GlassDim;

	FString Cr(const int32 Amount)
	{
		return FString::Printf(TEXT("%s cr"), *FText::AsNumber(Amount).ToString());
	}

	FString Minutes(const double Seconds)
	{
		return Seconds <= 0.0 ? FString(TEXT("out of time")) : FString::Printf(TEXT("%d min"), FMath::CeilToInt32(Seconds / 60.0));
	}

	FString Percent(const double Share)
	{
		return FString::Printf(TEXT("%.0f%%"), Share * 100.0);
	}

	const TCHAR* TieName(const int32 Tie)
	{
		return Tie <= -60 ? TEXT("at war") : Tie <= -30 ? TEXT("at odds") : Tie < 20 ? TEXT("indifferent") : Tie < 40 ? TEXT("on good terms") : TEXT("allies");
	}

	const TCHAR* TemperName(const ESpaceTemper Temper)
	{
		static const TCHAR* Names[] = {TEXT("steady"), TEXT("warm"), TEXT("sharp-tongued"), TEXT("fond of money"), TEXT("proud")};
		return Names[static_cast<int32>(Temper)];
	}

	/** The card for an item of the catalogue, in the state one stack of it is in. */
	FSpaceMenuDetail ItemCard(const FSpaceStack& Stack)
	{
		const FSpaceItemType& Type = SpaceItems::Type(Stack.Type);
		FSpaceMenuDetail Card;
		Card.Title = Type.Name;
		Card.Kind = Type.Kind == ESpaceItemKind::Component ? FString::Printf(TEXT("%s  ·  size %d  ·  grade %d"), SpaceItems::BayName(Type.Bay), Type.Size, Type.Grade) : FString(SpaceItems::KindName(Type.Kind));
		Card.Body = Type.What;
		Card.Glyph = Type.Glyph;
		if (Type.Stack <= 1)
		{
			Card.Stat(TEXT("Condition"), Percent(Stack.Condition), Stack.Condition).Colour = Health(Stack.Condition);
		}
		switch (Type.Kind)
		{
		case ESpaceItemKind::Weapon: Card.Stat(TEXT("Damage a shot"), FString::Printf(TEXT("%.0f"), Type.Power), Type.Power / 36.0); break;
		case ESpaceItemKind::Tool: if (Type.Power > 0.0) { Card.Stat(TEXT("Repair rate"), FString::Printf(TEXT("x%.1f"), Type.Power), Type.Power / 2.0); } break;
		case ESpaceItemKind::Apparel: Card.Stat(TEXT("Harm stopped"), Percent(Type.Power), Type.Power); break;
		case ESpaceItemKind::Consumable: Card.Stat(TEXT("Health restored"), FString::Printf(TEXT("%.0f"), Type.Power), Type.Power / 100.0); break;
		case ESpaceItemKind::Component: Card.Stat(TEXT("Rating"), FString::Printf(TEXT("x%.2f"), Type.Power), Type.Power / 1.65); break;
		default: break;
		}
		Card.Stat(TEXT("Mass"), Stack.Count > 1 ? FString::Printf(TEXT("%s  (%s each)"), *SpaceItems::MassText(Type.MassKg * Stack.Count), *SpaceItems::MassText(Type.MassKg)) : SpaceItems::MassText(Type.MassKg));
		Card.Stat(TEXT("Worth"), Cr(SpaceItems::Worth(Stack) * FMath::Max(Stack.Count, 1))).Colour = Amber;
		return Card;
	}

	FSpaceMenuDetail ItemCard(const int32 Item)
	{
		FSpaceStack Stack;
		Stack.Type = Item;
		Stack.Count = 1;
		return ItemCard(Stack);
	}

	/**
	 * A ship's plan: her bays where they lie in the hull, seen from above with the nose up, the
	 * lines that join them, and each coloured by the state it is in. One bay or line can be
	 * picked out. Under the plan, what is picked out in full.
	 */
	/** How good someone is at their work, 1 to 3, in a word. */
	FString Grade(const int32 Skill) { return Skill > 2 ? TEXT("Expert") : Skill == 2 ? TEXT("Skilled") : TEXT("New to it"); }

	/** Where one stands, from -100 to 100: a fine bar from ill will to good, neutral in the middle, and a mark on it. */
	void StandingBar(const FSpacePaint& Paint, const float X, const float Y, const float W, const int32 Standing)
	{
		SpaceHudArt::Round(Paint, X, Y, W, 5.f, 2.5f, Fade(Ink, .14f));
		const float Zero = X+W*.5f, At = X+W*FMath::Clamp((Standing+100)/200.f, 0.f, 1.f);
		if (FMath::Abs(At-Zero) > 3.f) { SpaceHudArt::Round(Paint, FMath::Min(Zero, At), Y, FMath::Abs(At-Zero), 5.f, 2.5f, Standing < 0 ? Red : Green); }
		Paint.Rect(Zero-.5f, Y-5.f, 1.f, 15.f, Fade(Ink, .4f));
		SpaceHudArt::Round(Paint, At-7.f, Y-4.5f, 14.f, 14.f, 7.f, Ink);
	}

	void DrawPlan(const FSpacePaint& Paint, const ASpaceShip& Ship, const float X, const float Y, const float W, const float H, const int32 FocusBay, const int32 FocusLine)
	{
		const FSpaceShipSystems& Machinery = Ship.Machinery();
		const TArray<FSpaceBay>& Bays = Machinery.Bays();
		if (Bays.IsEmpty())
		{
			return;
		}
		const float PlanH = H - 232.f;
		// Fit the hull and the bays' places into the plan: the ship's forward is up the page.
		const TArray<FVector2D>& Outline = Ship.Class().Outline;
		FBox2D Reach(ForceInit);
		for (const FSpaceBay& Bay : Bays)
		{
			Reach += FVector2D(Bay.AtM.Y, -Bay.AtM.X);
		}
		for (const FVector2D& Point : Outline)
		{
			Reach += FVector2D(Point.Y, -Point.X);
			Reach += FVector2D(-Point.Y, -Point.X);
		}
		const FVector2D Size(FMath::Max(Reach.GetSize().X, 4.0), FMath::Max(Reach.GetSize().Y, 4.0));
		const float Scale = FMath::Min((W - 36.f) / static_cast<float>(Size.X), (PlanH - 76.f) / static_cast<float>(Size.Y));
		const FVector2D Middle = Reach.GetCenter();
		const auto Place = [&](const double Forward, const double Right)
		{
			return FVector2D(X + W * 0.5f + (Right - Middle.X) * Scale, Y + 40.f + PlanH * 0.5f + (-Forward - Middle.Y) * Scale);
		};
		// Where each bay is drawn: where it lies, but stood apart from any other it would cover.
		TArray<FVector2D> Spots;
		for (const FSpaceBay& Bay : Bays)
		{
			// An engine is shown at her engine's mouth on its own side, not at the hatch it is served from.
			if (Bay.Kind == ESpaceBay::Engine && !Ship.Class().NozzlesM.IsEmpty())
			{
				const double Side = Bay.Name.Contains(TEXT("port")) ? -1.0 : Bay.Name.Contains(TEXT("starboard")) || Bay.Name.Contains(TEXT("stbd")) ? 1.0 : 0.0;
				const FVector4* Best = nullptr;
				for (const FVector4& Mouth : Ship.Class().NozzlesM)
				{
					if ((Side == 0.0 || Mouth.Y * Side > 0.0) && (!Best || Mouth.W > Best->W + .02)) { Best = &Mouth; }
				}
				if (Best) { Spots.Add(Place(FMath::Max(Best->X + 40.f / Scale, -Reach.Max.Y + 20.f / Scale), Best->Y)); continue; }
			}
			// What lies inside is spread to the sides, as far as the hull is wide there: a plan to read, not to measure.
			double Wide = 0.0;
			for (int32 Index = 0; Index + 1 < Outline.Num(); ++Index)
			{
				const FVector2D& P = Outline[Index];
				const FVector2D& Q = Outline[Index + 1];
				if ((P.X - Bay.AtM.X) * (Q.X - Bay.AtM.X) <= 0.0) { Wide = FMath::Max(Wide, FMath::Abs(P.X - Q.X) < .001 ? FMath::Max(P.Y, Q.Y) : FMath::Lerp(P.Y, Q.Y, (Bay.AtM.X - P.X) / (Q.X - P.X))); }
			}
			const double Room = FMath::Max(Wide - 24.f / Scale, FMath::Abs(Bay.AtM.Y));
			const bool bInside = Bay.Kind != ESpaceBay::Gun && Bay.Kind != ESpaceBay::Turret && Bay.Kind != ESpaceBay::Utility;
			Spots.Add(Place(Bay.AtM.X, bInside ? FMath::Clamp(Bay.AtM.Y * 2.6, -Room, Room) : Bay.AtM.Y));
		}
		constexpr double Apart = 47.0;
		for (int32 Round = 0; Round < 90; ++Round)
		{
			for (int32 A = 0; A < Spots.Num(); ++A)
			{
				for (int32 B = A + 1; B < Spots.Num(); ++B)
				{
					FVector2D Gap = Spots[B] - Spots[A];
					const double Far = Gap.Size();
					if (Far < Apart)
					{
						Gap = Far < 0.01 ? FVector2D(1.0, 0.3 * (B - A)) : Gap / Far;
						Spots[A] -= Gap * (Apart - Far) * 0.5;
						Spots[B] += Gap * (Apart - Far) * 0.5;
					}
				}
			}
		}
		const auto Spot = [&](const int32 Bay) { return Spots[Bay]; };
		// Her body as a soft shape, strip by strip, so that the plan reads as a ship before it reads as a diagram.
		for (float Down = Y + 40.f; Down < Y + 40.f + PlanH; Down += 3.f)
		{
			const double Forward = -((Down + 1.5 - (Y + 40.f + PlanH * 0.5f)) / Scale + Middle.Y);
			TArray<double, TInlineAllocator<8>> Cuts;
			for (int32 Index = 0; Index + 1 < Outline.Num(); ++Index)
			{
				const FVector2D& P = Outline[Index];
				const FVector2D& Q = Outline[Index + 1];
				if ((P.X > Forward) != (Q.X > Forward)) { Cuts.Add(FMath::Lerp(P.Y, Q.Y, (Forward - P.X) / (Q.X - P.X))); }
			}
			if (Cuts.Num() % 2) { Cuts.Add(0.0); }
			Cuts.Sort();
			for (int32 Index = 0; Index + 1 < Cuts.Num(); Index += 2)
			{
				const float Wide = static_cast<float>((Cuts[Index + 1] - Cuts[Index]) * Scale);
				if (Cuts[Index] < .01) { Paint.Rect(static_cast<float>(Place(Forward, -Cuts[Index + 1]).X), Down, Wide * 2.f, 3.f, Fade(Ink, .055f)); continue; }
				Paint.Rect(static_cast<float>(Place(Forward, Cuts[Index]).X), Down, Wide, 3.f, Fade(Ink, .055f));
				Paint.Rect(static_cast<float>(Place(Forward, -Cuts[Index + 1]).X), Down, Wide, 3.f, Fade(Ink, .055f));
			}
		}
		// The hull's edge, faintly: one half and its mirror.
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			for (int32 Index = 0; Index + 1 < Outline.Num(); ++Index)
			{
				Paint.Line(Place(Outline[Index].X, Outline[Index].Y * Side), Place(Outline[Index + 1].X, Outline[Index + 1].Y * Side), Fade(Ink, .42f), 1.5f);
			}
		}
		Paint.Text(FString::Printf(TEXT("Hull %.0f%%     Shields %.0f of %.0f"), Ship.HullLevel() * 100.0, Ship.Shield() * Ship.ShieldPoints(), Ship.ShieldPoints()), X + 6.f, Y + 3.f, 17.f,
			Ship.HullLevel() < 0.6 ? Amber : InkDim, FSpacePaint::Left, FSpacePaint::Medium);
		Paint.Text(FString::Printf(TEXT("Plant gives %.0f%% of demand"), Machinery.PowerShare() * 100.0), X + W - 6.f, Y + 3.f, 17.f, Machinery.PowerShare() < 0.98 ? Amber : InkDim, FSpacePaint::Right,
			FSpacePaint::Medium);
		// The lines first, under the bays.
		static const FLinearColor KindColours[] = {Amber, Glass, Ink, Green};
		for (int32 Index = 0; Index < Machinery.Conduits().Num(); ++Index)
		{
			const FSpaceConduit& Line = Machinery.Conduits()[Index];
			if (!Bays.IsValidIndex(Line.From) || !Bays.IsValidIndex(Line.To))
			{
				continue;
			}
			const FVector2D A = Spot(Line.From);
			const FVector2D B = Spot(Line.To);
			const bool bOn = Index == FocusLine || Line.From == FocusBay || Line.To == FocusBay;
			const FLinearColor Colour = Line.IsBroken() ? Red : KindColours[static_cast<int32>(Line.Kind)];
			const float Alpha = Line.IsBroken() ? 0.95f : bOn ? 0.85f : 0.10f + 0.06f * Line.Health;
			// Drawn as on a wiring plan: along the hull, then across it, with the corner cut.
			const float Cut = FMath::Min3(9.f, static_cast<float>(FMath::Abs(B.X - A.X)) * .5f, static_cast<float>(FMath::Abs(B.Y - A.Y)) * .5f);
			const FVector2D Corner(A.X, B.Y);
			const FVector2D Way[] = {A, Corner - FVector2D(0., FMath::Sign(B.Y - A.Y) * Cut), Corner + FVector2D(FMath::Sign(B.X - A.X) * Cut, 0.), B};
			for (int32 Leg = 0; Leg < 3; ++Leg)
			{
				const FVector2D& P = Way[Leg];
				const FVector2D& Q = Way[Leg + 1];
				if (!Line.IsBroken()) { Paint.Line(P, Q, Fade(Colour, Alpha), bOn ? 2.2f : 1.2f); continue; }
				// A parted line is drawn in pieces.
				const int32 Pieces = FMath::Max(1, FMath::RoundToInt(FVector2D::Distance(P, Q) / 7.0));
				for (int32 Piece = 0; Piece < Pieces; Piece += 2)
				{
					Paint.Line(FMath::Lerp(P, Q, Piece / static_cast<double>(Pieces)), FMath::Lerp(P, Q, FMath::Min(1.0, (Piece + 1) / static_cast<double>(Pieces))), Fade(Colour, Alpha), 2.f);
				}
			}
		}
		// The bays.
		for (int32 Index = 0; Index < Bays.Num(); ++Index)
		{
			const FSpaceBay& Bay = Bays[Index];
			const FVector2D At = Spot(Index);
			const bool bOn = Index == FocusBay;
			const float Half = bOn ? 19.f : 13.f;
			const FLinearColor Colour = !Bay.IsFitted() ? Fade(Glass, 0.35f) : !Bay.bOn ? InkDim : Bay.IsFailed() ? Red : Health(Bay.Health);
			// (The one picked out is lit: dark on its own colour.)
			SpaceHudArt::Round(Paint, At.X - Half, At.Y - Half, Half * 2.f, Half * 2.f, 8.f, Deeper);
			SpaceHudArt::Round(Paint, At.X - Half, At.Y - Half, Half * 2.f, Half * 2.f, 8.f, bOn ? Active : Fade(Colour, .17f));
			if (Bay.IsFitted())
			{
				Glyph(Paint, SpaceItems::Type(Bay.Item).Glyph, At.X - Half + 4.f, At.Y - Half + 4.f, Half * 2.f - 8.f, bOn ? Deeper : Colour);
				// How sound it is, as a strip under it.
				if (Bay.Health < .97f || bOn) { Meter(Paint, At.X - Half, At.Y + Half + 3.f, Half * 2.f, 2.5f, Bay.Health, Colour); }
			}
		}
		// What is picked out, in full, under the plan.
		const float InfoY = Y + PlanH + 40.f;
		Paint.Rect(X, InfoY - 10.f, W, 1.f, Fade(Ink, 0.12f));
		if (Bays.IsValidIndex(FocusBay))
		{
			const FSpaceBay& Bay = Bays[FocusBay];
			Label(Paint, SpaceItems::BayName(Bay.Kind), X + 6.f, InfoY, 14.f, InkDim);
			Paint.Text(Bay.Name, X + 6.f, InfoY + 20.f, 27.f, Ink, FSpacePaint::Left, FSpacePaint::Medium);
			Paint.Text(Bay.IsFitted() ? SpaceItems::Type(Bay.Item).Name : FString(TEXT("nothing fitted")), X + W - 6.f, InfoY + 24.f, 21.f, Bay.IsFitted() ? Ink : InkDim, FSpacePaint::Right,
				FSpacePaint::Medium);
			if (Bay.IsFitted())
			{
				const auto Row = [&](const int32 Nth, const TCHAR* Name, const double Share, const FLinearColor& Colour, const FString& Words)
				{
					const float RowY = InfoY + 64.f + Nth * 30.f;
					Label(Paint, Name, X + 6.f, RowY, 14.f, InkDim);
					Meter(Paint, X + 120.f, RowY + 5.f, W - 230.f, 4.f, Share, Colour);
					Paint.Text(Words, X + W - 6.f, RowY - 4.f, 19.f, Colour, FSpacePaint::Right, FSpacePaint::Medium);
				};
				Row(0, TEXT("health"), Bay.Health, Health(Bay.Health), Bay.IsFailed() ? FString(TEXT("Failed")) : Percent(Bay.Health));
				Row(1, TEXT("wear"), Bay.Wear, Health(1.0 - Bay.Wear), Percent(Bay.Wear));
				Row(2, TEXT("heat"), Bay.Heat, Health(1.0 - Bay.Heat), Percent(Bay.Heat));
				Row(3, TEXT("power"), Bay.Fed, Bay.bOn ? Health(Bay.Fed) : InkDim, !Bay.bOn ? FString(TEXT("Off")) : Percent(Bay.Fed));
			}
		}
		else if (Machinery.Conduits().IsValidIndex(FocusLine))
		{
			const FSpaceConduit& Line = Machinery.Conduits()[FocusLine];
			static const TCHAR* KindNames[] = {TEXT("power line"), TEXT("coolant line"), TEXT("control line"), TEXT("fuel line")};
			Label(Paint, KindNames[static_cast<int32>(Line.Kind)], X + 6.f, InfoY, 14.f, InkDim);
			Paint.Text(Line.Name, X + 6.f, InfoY + 20.f, 27.f, Ink, FSpacePaint::Left, FSpacePaint::Medium);
			Label(Paint, TEXT("health"), X + 6.f, InfoY + 64.f, 14.f, InkDim);
			Meter(Paint, X + 120.f, InfoY + 69.f, W - 230.f, 4.f, Line.Health, Health(Line.Health));
			Paint.Text(Line.IsBroken() ? FString(TEXT("Parted")) : Percent(Line.Health), X + W - 6.f, InfoY + 60.f, 19.f, Health(Line.Health), FSpacePaint::Right, FSpacePaint::Medium);
		}
		else
		{
			Wrapped(Paint, TEXT("Every bay holds a component that can be hurt, worn out, mended, or taken out for a better one. Amber lines carry power from the plant, blue carry coolant, white the flight computer's word, green fuel."),
				X + 6.f, InfoY + 6.f, W - 12.f, 19.f, InkDim, 1.4f);
		}
	}

	/** A faction's card beside the list: its mark, how it holds the player, and how it stands with the rest. */
	void DrawFaction(const FSpacePaint& Paint, const FSpaceFactions& Factions, const ESpaceFaction Which, const float X, const float Y, const float W, const float H)
	{
		const FSpaceFactionInfo& Info = FSpaceFactions::Info(Which);
		const FLinearColor Colour = Info.Colour;
		Glyph(Paint, Info.Emblem, X + W * 0.5f - 75.f, Y + 10.f, 150.f, Colour, 4.f);
		Paint.Text(Info.Name, X + W * 0.5f, Y + 178.f, 30.f, Ink, FSpacePaint::Centre, FSpacePaint::Medium);
		Wrapped(Paint, Info.What, X + 20.f, Y + 224.f, W - 40.f, 19.f, InkDim, 1.36f);
		// Standing, from -100 to 100, with the steps marked.
		const float BarY = Y + 318.f;
		const int32 Standing = Factions.Standing(Which);
		Label(Paint, TEXT("they hold you"), X + 20.f, BarY - 26.f, 14.f, InkDim);
		Paint.Text(FString::Printf(TEXT("%s  %+d"), FSpaceFactions::StandingName(Factions.Tier(Which)), Standing), X + W - 20.f, BarY - 32.f, 22.f, Colour, FSpacePaint::Right, FSpacePaint::Medium);
		const float BarW = W - 40.f;
		StandingBar(Paint, X + 20.f, BarY, BarW, Standing);
		// The others.
		float Down = BarY + 54.f;
		Label(Paint, TEXT("how they stand with the others"), X + 20.f, Down, 14.f, InkDim);
		Down += 28.f;
		for (int32 Index = 0; Index < static_cast<int32>(ESpaceFaction::Count) && Down + 34.f < Y + H; ++Index)
		{
			const ESpaceFaction Other = static_cast<ESpaceFaction>(Index);
			if (Other == Which || Other > ESpaceFaction::Commonwealth)
			{
				continue; // (Helion's own, and the galactic government over them)
			}
			const FSpaceFactionInfo& Theirs = FSpaceFactions::Info(Other);
			const int32 Tie = Factions.Between(Which, Other);
			Glyph(Paint, Theirs.Emblem, X + 20.f, Down, 26.f, Theirs.Colour);
			Paint.Text(Theirs.Name, X + 58.f, Down + 1.f, 21.f, Ink);
			Paint.Text(TieName(Tie), X + W - 20.f, Down + 2.f, 19.f, Tie <= -30 ? Red : Tie >= 20 ? Green : InkDim, FSpacePaint::Right, FSpacePaint::Medium);
			Down += 36.f;
		}
	}
}

// --- a port's services ------------------------------------------------------------------------

void ASpaceGameMode::OpenServices(const int32 Place, const FString& Role)
{
	if (!Economy.MarketAt(Place))
	{
		return;
	}
	MenuOpenedFrame = GFrameCounter;
	const FString Name = System.Place(Place).Name;
	const ESpaceFaction Owner = Factions.Owner(Place);
	if (!Factions.Serves(Owner))
	{
		// Not welcome: nothing is to be had here until amends are made.
		MenuStack.Open([this, Place, Name, Owner](FSpaceMenuPage& Page)
		{
			Page.Title = Name;
			Page.Glyph = TEXT("lock");
			Page.Accent = Red;
			Page.Subtitle = FString::Printf(TEXT("The %s will not deal with you: you are %s to them."), FSpaceFactions::Info(Owner).Name, FSpaceFactions::StandingName(Factions.Tier(Owner)));
			Page.Status = BooksStatus();
			const int32 Fine = FMath::Max(-9 - Factions.Standing(Owner), 0) * 90;
			FSpaceMenuRow& Pay = Page.Add(TEXT("Make amends"), TEXT("a fine, and your name is cleared as far as Wary"), Cr(Fine));
			Pay.Glyph = TEXT("credits");
			Pay.Colour = Fine <= Economy.Credits() ? Glass : Dim;
			Pay.Hint = Fine <= Economy.Credits() ? TEXT("they will serve you again, at a markup") : TEXT("more than you have");
			Pay.Act = [this, Owner, Fine, Place]()
			{
				if (Economy.Spend(Fine))
				{
					Factions.Adjust(Owner, -9.0 - Factions.Standing(Owner), TEXT("fine paid"));
					MenuStack.Close();
					OpenServices(Place, FString());
				}
			};
			Page.Add(TEXT("Leave")).Act = [this]() { MenuStack.Close(); };
			Page.Art = [this, Owner](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, int32) { DrawFaction(Paint, Factions, Owner, X, Y, W, H); };
		});
		return;
	}
	// Whatever was being carried here is handed over at the door.
	Announce(Economy.Arrive(Place));
	// Whoever was spoken to goes straight to their own business.
	ServiceTab = Role == TEXT("dock_master") ? 1 : Role == TEXT("mechanic") ? 2 : Role == TEXT("bartender") ? 3 : 0;
	MenuStack.Open([this, Place](FSpaceMenuPage& Page) { ServicePage(Page, Place); });
}

void ASpaceGameMode::ServicePage(FSpaceMenuPage& Page, const int32 Place)
{
	const ESpaceFaction Owner = Factions.Owner(Place);
	const bool bOwned = Owner < ESpaceFaction::Count;
	Page.Tabs = {TEXT("Market"), TEXT("Jobs"), TEXT("Shipyard"), TEXT("Crew")};
	if (bOwned)
	{
		Page.Tabs.Add(FSpaceFactions::Info(Owner).Short);
	}
	ServiceTab = FMath::Clamp(ServiceTab, 0, Page.Tabs.Num() - 1);
	switch (ServiceTab)
	{
	case 0: MarketPage(Page, Place); break;
	case 1: JobsPage(Page, Place); break;
	case 2: YardPage(Page, Place); break;
	case 3: CrewPage(Page, Place); break;
	default: FactionPage(Page, Owner, Place); break;
	}
	Page.Title = System.Place(Place).Name;
	if (Page.Subtitle.IsEmpty())
	{
		Page.Subtitle = FString::Printf(TEXT("%s  ·  day %d"), *System.Place(Place).What, Economy.Day());
		if (const FSpaceHold* Held = bOwned ? Factions.Hold(Place) : nullptr)
		{
			// Who has it, how firmly, and who is waiting.
			Page.Subtitle += FString::Printf(TEXT("  ·  held by the %s, their grip %s; the %s want it"), FSpaceFactions::Info(Owner).Name, FSpaceFactions::GripName(Held->Grip),
				FSpaceFactions::Info(Held->Rival).Name);
		}
	}
	Page.Status = BooksStatus();
	Page.Tab = ServiceTab;
	Page.OnTab = [this](const int32 Tab) { ServiceTab = Tab; };
}

void ASpaceGameMode::MarketPage(FSpaceMenuPage& Page, const int32 Place)
{
	const ESpaceFaction Owner = Factions.Owner(Place);
	Page.Glyph = TEXT("market");
	Page.Subtitle = FString::Printf(TEXT("Prices move with what the place holds. Your terms here: pay x%.2f, paid x%.2f."), Economy.Rates(Place).X, Economy.Rates(Place).Y);
	Page.SideKeys = TEXT("sell / buy a tonne");
	Page.Heading(TEXT("good"), TEXT("in stock      aboard"), TEXT("buy       sell"));
	for (int32 Index = 0; Index < static_cast<int32>(ESpaceGood::Count); ++Index)
	{
		const ESpaceGood Which = static_cast<ESpaceGood>(Index);
		const FSpaceGoodInfo& Info = FSpaceEconomy::Good(Which);
		const FSpaceItemType& Type = SpaceItems::Type(SpaceItems::OfGood(Index));
		if (!Economy.Trades(Place, Which))
		{
			if (Economy.Held(Which) > 0)
			{
				FSpaceMenuRow& Row = Page.Add(Info.Name, FString::Printf(TEXT("%d t aboard"), Economy.Held(Which)), TEXT("not wanted here"));
				Row.Colour = Dim;
				Row.Glyph = Type.Glyph;
			}
			continue;
		}
		const FSpaceStock& Stock = Economy.MarketAt(Place)->Goods[Index];
		const int32 Buy = Economy.BuyPrice(Place, Which);
		const int32 Sell = Economy.SellPrice(Place, Which);
		FSpaceMenuRow& Row = Page.Add(Info.Name, FString::Printf(TEXT("%3.0f t      %3d t"), Stock.Stock, Economy.Held(Which)), FString::Printf(TEXT("%5d     %5d"), Buy, Sell));
		Row.Glyph = Type.Glyph;
		Row.Colour = Economy.Held(Which) > 0 ? Amber : Glass;
		Row.ActRight = [this, Place, Which]() { Economy.Buy(Place, Which, 1); };
		Row.ActLeft = [this, Place, Which]() { Economy.Sell(Place, Which, 1); };
		const bool bCheap = Buy < Info.BasePrice * 0.9;
		const bool bDear = Sell > Info.BasePrice * 1.1;
		Row.Hint = bCheap ? TEXT("cheap here: they make it") : bDear ? TEXT("dear here: they are short of it") : TEXT("about what it is worth anywhere");
		Row.Detail.Title = Info.Name;
		Row.Detail.Kind = TEXT("trade goods, by the tonne");
		Row.Detail.Glyph = Type.Glyph;
		Row.Detail.Body = Stock.Flow > 0.0 ? TEXT("Made here. The more the place holds, the less it asks; carry it to somewhere that uses it.")
			: Stock.Flow < 0.0 ? TEXT("Used up here. The less the place holds, the more it pays; bring it from somewhere that makes it.") : TEXT("Traded here, neither made nor used.");
		if (const FSpaceSettlement* Town = Sim.Settlement(Place))
		{
			// What the place really makes and uses of it now, and what is on its way here.
			int32 Coming = 0;
			for (const FSpaceFleet* Each : Sim.Inbound(Place))
			{
				Coming += Each->Cargo[Index];
			}
			Row.Detail.Body = FString::Printf(TEXT("Made here: %.1f t an hour. Used here: %.1f t an hour.%s%s"), Town->LastMade[Index], Town->LastUsed[Index],
				Coming > 0 ? *FString::Printf(TEXT(" On its way here: %d t."), Coming) : TEXT(""),
				Town->Short[Index] > 0.2 ? TEXT(" Its people are going without, and its owners pay over the odds for it.") : TEXT(""));
			if (Town->Short[Index] > 0.2)
			{
				Row.Hint = TEXT("they are going without: they pay over the odds for it");
			}
		}
		Row.Detail.Stat(TEXT("You pay"), Cr(Buy), Buy / (Info.BasePrice * 3.0)).Colour = bCheap ? Green : Glass;
		Row.Detail.Stat(TEXT("They pay you"), Cr(Sell), Sell / (Info.BasePrice * 3.0)).Colour = bDear ? Green : Glass;
		Row.Detail.Stat(TEXT("Worth elsewhere, about"), Cr(FMath::RoundToInt32(Info.BasePrice)));
		Row.Detail.Stat(TEXT("In stock here"), FString::Printf(TEXT("%.0f t"), Stock.Stock), Stock.Stock / FMath::Max(Stock.Target * 1.8, 1.0));
		Row.Detail.Stat(TEXT("In your hold"), FString::Printf(TEXT("%d t"), Economy.Held(Which)), Economy.Held(Which) / FMath::Max(static_cast<double>(Economy.HoldSize()), 1.0)).Colour = Amber;
	}
}

void ASpaceGameMode::JobsPage(FSpaceMenuPage& Page, const int32 Place)
{
	Page.Glyph = TEXT("jobs");
	Page.Subtitle = FString::Printf(TEXT("Up to %d jobs in hand at once. Deliveries are handed over on landing; work done raises your name with whoever gave it."), static_cast<int32>(FSpaceEconomy::MaxJobs));
	const auto Line = [this, &Page](const FSpaceJob* Job, const bool bTaken)
	{
		const int32 Id = Job->Id;
		static const TCHAR* Glyphs[] = {TEXT("box"), TEXT("core"), TEXT("ore"), TEXT("kite"), TEXT("star")};
		static const TCHAR* KindNames[] = {TEXT("haul"), TEXT("courier run"), TEXT("supply contract"), TEXT("bounty"), TEXT("escort")};
		const double Left = Job->Deadline - Economy.Now() - (bTaken ? 0.0 : 240.0);
		FSpaceMenuRow& Row = Page.Add(Job->Title, Minutes(Left), TEXT("+") + Cr(Job->Reward));
		Row.Glyph = Glyphs[static_cast<int32>(Job->Kind)];
		Row.Colour = bTaken ? Amber : Glass;
		const FString Why = bTaken ? FString() : Economy.CannotTake(Id);
		Row.Hint = bTaken ? FString(TEXT("in hand")) : Why.IsEmpty() ? FString(TEXT("Enter takes the job")) : Why;
		Row.Detail.Title = Job->Title;
		Row.Detail.Kind = KindNames[static_cast<int32>(Job->Kind)];
		Row.Detail.Glyph = Row.Glyph;
		Row.Detail.Body = Job->Text;
		Row.Detail.Accent = bTaken ? Amber : Glass;
		Row.Detail.Stat(TEXT("Pays"), Cr(Job->Reward)).Colour = Amber;
		Row.Detail.Stat(TEXT("Time"), Minutes(Left), FMath::Clamp(Left / 2700.0, 0.0, 1.0));
		if (Job->To >= 0)
		{
			Row.Detail.Stat(Job->Kind == FSpaceJob::EKind::Bounty ? TEXT("Where they are") : TEXT("Deliver to"), System.Place(Job->To).Name);
		}
		if (Job->Giver >= 0)
		{
			const ESpaceFaction Giver = static_cast<ESpaceFaction>(Job->Giver);
			Row.Detail.Stat(TEXT("For"), FSpaceFactions::Info(Giver).Name).Colour = FSpaceFactions::Info(Giver).Colour;
		}
		if (Job->Kind == FSpaceJob::EKind::Haul)
		{
			Row.Detail.Stat(TEXT("Room needed"), FString::Printf(TEXT("%d t of %d free"), Job->Tonnes, Economy.HoldRoom() + (bTaken ? Job->Tonnes : 0)));
		}
		else if (Job->Kind == FSpaceJob::EKind::Supply)
		{
			Row.Detail.Stat(TEXT("Aboard now"), FString::Printf(TEXT("%d of %d t"), Economy.Held(Job->Good), Job->Tonnes), Economy.Held(Job->Good) / FMath::Max(static_cast<double>(Job->Tonnes), 1.0));
		}
		else if (Job->Kind == FSpaceJob::EKind::Bounty)
		{
			Row.Detail.Stat(TEXT("Ships to destroy"), FString::FromInt(Job->Targets));
		}
		else if (Job->Kind == FSpaceJob::EKind::Escort)
		{
			if (const FSpaceFleet* Convoy = Sim.Fleet(Job->Fleet))
			{
				Row.Detail.Stat(TEXT("Convoy"), FString::Printf(TEXT("%s, %d ships"), *Convoy->Name, Convoy->Ships));
			}
			Row.Detail.Stat(TEXT("Waiting at"), System.Place(Job->From).Name);
		}
		if (!bTaken)
		{
			Row.Act = [this, Id]()
			{
				if (Economy.Take(Id))
				{
					const FSpaceJob* Taken = Economy.Job(Id);
					// The ship's own computer is told where the job goes.
					if (Ship && Taken && Taken->To >= 0)
					{
						Ship->SetDestination(Taken->To);
					}
					Announce(TEXT("JOB TAKEN: ") + (Taken ? Taken->Title : FString()));
				}
			};
		}
	};
	Page.Heading(TEXT("on offer here"), TEXT("time"), TEXT("pays"));
	for (const FSpaceJob* Job : Economy.Board(Place))
	{
		Line(Job, false);
	}
	if (Economy.Taken().Num() > 0)
	{
		Page.Heading(TEXT("in hand"), TEXT("time left"), TEXT("pays"));
		for (const FSpaceJob* Job : Economy.Taken())
		{
			Line(Job, true);
		}
	}
	// Prisoners in the brig: the port's business too.
	PrisonerRows(Page, Place);
}

void ASpaceGameMode::YardPage(FSpaceMenuPage& Page, const int32 Place)
{
	Page.Glyph = TEXT("yard");
	Page.Subtitle = TEXT("Repairs, overhauls, components and stores. Fuel is taken on as the ship stands on the pad, and charged as it goes.");
	if (!Ship)
	{
		return;
	}
	FSpaceShipSystems& Machinery = Ship->Machinery();
	FSpaceMenuRow& Fuel = Page.Add(TEXT("Jump fuel"), Percent(Ship->JumpFuel()), FString::Printf(TEXT("%s a full tank"), *Cr(FuelPrice)));
	Fuel.Colour = Dim;
	Fuel.Glyph = TEXT("tank");
	Fuel.Meter = Ship->JumpFuel();
	const int32 HullBill = FMath::CeilToInt32((1.0 - Ship->HullLevel()) * 24.0 * Ship->HullPoints());
	FSpaceMenuRow& Mend = Page.Add(TEXT("Repair the hull"), FString::Printf(TEXT("%.0f%% sound"), Ship->HullLevel() * 100.0), HullBill > 0 ? Cr(HullBill) : FString(TEXT("nothing to mend")));
	Mend.Glyph = TEXT("plate");
	Mend.Meter = Ship->HullLevel();
	Mend.MeterColour = Health(Ship->HullLevel());
	Mend.Colour = HullBill > 0 ? Glass : Dim;
	Mend.Hint = HullBill > Economy.Credits() ? TEXT("more than you have") : TEXT("");
	if (HullBill > 0)
	{
		Mend.Act = [this, HullBill]()
		{
			if (Economy.Spend(HullBill))
			{
				Ship->Repair();
			}
		};
	}
	const int32 Bill = Machinery.RepairBill();
	FSpaceMenuRow& Fix = Page.Add(TEXT("Repair the machinery"), FString::Printf(TEXT("worst %.0f%%, mean %.0f%%"), Machinery.WorstHealth() * 100.f, Machinery.MeanHealth() * 100.f),
		Bill > 0 ? Cr(Bill) : FString(TEXT("all sound")));
	Fix.Glyph = TEXT("tool");
	Fix.Meter = Machinery.MeanHealth();
	Fix.MeterColour = Health(Machinery.WorstHealth());
	Fix.Colour = Bill > 0 ? Glass : Dim;
	Fix.Hint = Bill > Economy.Credits() ? TEXT("more than you have") : TEXT("every component and line made sound; wear stays until an overhaul");
	if (Bill > 0)
	{
		Fix.Act = [this, Bill]()
		{
			if (Economy.Spend(Bill))
			{
				Ship->Machinery().RepairAll(false);
			}
		};
	}
	const int32 Overhaul = Machinery.OverhaulBill();
	FSpaceMenuRow& Strip = Page.Add(TEXT("Overhaul"), TEXT("stripped and made as new"), Overhaul > 0 ? Cr(Overhaul) : FString(TEXT("nothing worn")));
	Strip.Glyph = TEXT("part");
	Strip.Colour = Overhaul > 0 ? Glass : Dim;
	Strip.Hint = Overhaul > Economy.Credits() ? TEXT("more than you have") : TEXT("takes the hours off every component too: a worn machine faults often and cannot be made sound in the field");
	if (Overhaul > 0)
	{
		Strip.Act = [this, Overhaul]()
		{
			if (Economy.Spend(Overhaul))
			{
				Ship->Machinery().RepairAll(true);
			}
		};
	}
	FSpaceMenuRow& Yard = Page.Add(TEXT("Ships"), FString::Printf(TEXT("%d kinds built; %d of yours laid up"), SpaceShips::Classes().FilterByPredicate([](const FSpaceShipClass& Kind) { return !Superseded(Kind); }).Num(), LaidUp.Num()));
	Yard.Glyph = TEXT("ship");
	Yard.Hint = TEXT("ships for sale, and your own that are laid up: Enter to look");
	Yard.Act = [this, Place]() { MenuStack.Push([this, Place](FSpaceMenuPage& Next) { ShipsPage(Next, Place); }); };
	FSpaceMenuRow& Stores = Page.Add(TEXT("Stores"), TEXT("spares, splices, patches, tools, arms"));
	Stores.Glyph = TEXT("box");
	Stores.Hint = TEXT("what you carry yourself: Enter to look");
	Stores.Act = [this, Place]() { MenuStack.Push([this, Place](FSpaceMenuPage& Next) { StoresPage(Next, Place); }); };
	// Her gear and ramp, and whether the flight computer works them for the pilot.
	if (Ship->HasMovingGear() || Ship->HasRampDoor())
	{
		const auto Word = [](const double Now, const bool bGoing, const TCHAR* Out, const TCHAR* In)
		{
			return Now >= 0.999 ? FString(Out) : Now <= 0.001 ? FString(In) : FString::Printf(TEXT("%s (%.0f%%)"), bGoing ? Out : In, Now * 100.0);
		};
		FSpaceMenuRow& Gear = Page.Add(TEXT("Gear and ramp"), FString::Printf(TEXT("gear %s, ramp %s"), *Word(Ship->GearState(), Ship->IsGearGoingDown(), TEXT("down"), TEXT("up")),
			*Word(Ship->RampState(), Ship->IsRampGoingOpen(), TEXT("open"), TEXT("shut"))), Ship->bAutoGear ? TEXT("assist on") : TEXT("by hand"));
		Gear.Glyph = TEXT("ship");
		Gear.Hint = TEXT("Enter: the assist on or off (on, the gear goes up once she is clear and down to land, and the ramp shuts as she lifts). G and K work them; K too from near her on foot");
		Gear.Act = [this]() { Ship->bAutoGear = !Ship->bAutoGear; Announce(Ship->bAutoGear ? FString(TEXT("GEAR AND RAMP ASSIST ON")) : FString(TEXT("GEAR AND RAMP BY HAND"))); };
	}
	Page.Heading(TEXT("bays"), TEXT("fitted"), TEXT("health"));
	TArray<int32> BayOfRow;
	BayOfRow.Init(-1, Page.Rows.Num());
	for (int32 Index = 0; Index < Machinery.Bays().Num(); ++Index)
	{
		const FSpaceBay& Slot = Machinery.Bays()[Index];
		FSpaceMenuRow& Row = Page.Add(Slot.Name, Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Name : FString(TEXT("empty")), Slot.IsFitted() ? Percent(Slot.Health) : FString(TEXT("-")));
		Row.Glyph = Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Glyph : FString(TEXT("box"));
		Row.Colour = !Slot.IsFitted() ? Dim : Slot.Health < 0.6f ? Amber : Glass;
		if (Slot.IsFitted())
		{
			Row.Meter = Slot.Health;
			Row.MeterColour = Health(Slot.Health);
		}
		Row.Hint = FString::Printf(TEXT("%s: Enter to see what fits"), SpaceItems::BayName(Slot.Kind));
		Row.Act = [this, Place, Index]() { MenuStack.Push([this, Place, Index](FSpaceMenuPage& Next) { BayPage(Next, Place, Index); }); };
		BayOfRow.Add(Index);
	}
	Page.Art = [this, BayOfRow](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, const int32 Cursor)
	{
		if (Ship)
		{
			DrawPlan(Paint, *Ship, X, Y, W, H, BayOfRow.IsValidIndex(Cursor) ? BayOfRow[Cursor] : -1, -1);
		}
	};
}

void ASpaceGameMode::BayPage(FSpaceMenuPage& Page, const int32 Place, const int32 Bay)
{
	if (!Ship || !Ship->Machinery().Bays().IsValidIndex(Bay))
	{
		return;
	}
	const FSpaceBay& Slot = Ship->Machinery().Bays()[Bay];
	const ESpaceFaction Owner = Factions.Owner(Place);
	Page.Title = Slot.Name;
	Page.Glyph = Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Glyph : FString(TEXT("box"));
	Page.Subtitle = Slot.IsFitted() ? FString::Printf(TEXT("Fitted: %s  ·  health %.0f%%  ·  wear %.0f%%  ·  the yard gives %s for it"), *SpaceItems::Type(Slot.Item).Name, Slot.Health * 100.f,
		Slot.Wear * 100.f, *Cr(TradeIn(Bay))) : FString(TEXT("Nothing fitted."));
	Page.Status = BooksStatus();
	Page.Heading(TEXT("fits this bay"), TEXT("rating"), TEXT("price, less the old one"));
	const int32 Sold = Factions.GradeSold(Owner);
	const double Current = Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Power : 0.0;
	for (const int32 Item : SpaceItems::ForBay(Slot.Kind, Ship->Machinery().Size()))
	{
		const FSpaceItemType& Type = SpaceItems::Type(Item);
		const bool bFitted = Slot.Item == Item;
		const int32 Bill = ComponentPrice(Place, Item) - TradeIn(Bay);
		const bool bSold = Type.Grade <= Sold;
		FSpaceMenuRow& Row = Page.Add(Type.Name, FString::Printf(TEXT("x%.2f"), Type.Power), bFitted ? FString(TEXT("FITTED")) : !bSold ? FString(TEXT("not for you")) : Cr(Bill));
		Row.Glyph = Type.Glyph;
		Row.Colour = bFitted ? Amber : bSold && Bill <= Economy.Credits() ? Glass : Dim;
		Row.Hint = bFitted ? FString(TEXT("this is what is in the bay now")) : !bSold ? FString::Printf(TEXT("the %s sell this only to those they %s"), FSpaceFactions::Info(Owner).Short, Type.Grade >= 3 ? TEXT("trust") : TEXT("like"))
			: Bill > Economy.Credits() ? FString(TEXT("more than you have")) : FString(TEXT("Enter buys it and has it fitted"));
		Row.Detail = ItemCard(Item);
		if (!bFitted && Current > 0.0)
		{
			Row.Detail.Stat(TEXT("Against what is fitted"), FString::Printf(TEXT("%+.0f%%"), (Type.Power / Current - 1.0) * 100.0)).Colour = Type.Power >= Current ? Green : Red;
		}
		Row.Detail.Stat(TEXT("To you here"), bSold ? Cr(ComponentPrice(Place, Item)) : FString(TEXT("not sold to you"))).Colour = Amber;
		if (!bFitted && bSold)
		{
			Row.Act = [this, Place, Bay, Item]()
			{
				if (FitComponent(Place, Bay, Item, true))
				{
					Announce(FString::Printf(TEXT("FITTED: %s"), *SpaceItems::Type(Item).Name.ToUpper()));
				}
			};
		}
	}
	if (Slot.IsFitted())
	{
		FSpaceMenuRow& Out = Page.Add(TEXT("Take it out and sell it"), FString(), TEXT("+") + Cr(TradeIn(Bay)));
		Out.Hint = TEXT("the bay is left empty");
		Out.Act = [this, Bay]()
		{
			Economy.Pay(TradeIn(Bay));
			Ship->Machinery().Swap(Bay, -1);
		};
		FSpaceMenuRow& Stow = Page.Add(TEXT("Take it out and stow it in the hold"), FString(), SpaceItems::MassText(SpaceItems::Type(Slot.Item).MassKg));
		const bool bRoom = Economy.Hold().Fits(Slot.Item) > 0;
		Stow.Colour = bRoom ? Glass : Dim;
		Stow.Hint = bRoom ? TEXT("kept as a spare: it can be fitted again from the ship's own page") : TEXT("no room in the hold");
		if (bRoom)
		{
			Stow.Act = [this, Bay]()
			{
				const FSpaceStack Old = Ship->Machinery().Swap(Bay, -1);
				Economy.Hold().Add(Old.Type, 1, Old.Condition);
			};
		}
	}
	Page.Add(TEXT("Back")).Act = [this]() { MenuStack.Back(); };
}

void ASpaceGameMode::ShipsPage(FSpaceMenuPage& Page, const int32 Place)
{
	Page.Title = TEXT("Ships at ") + SpaceUi::Proper(System.Place(Place).Name);
	Page.Glyph = TEXT("ship");
	Page.Subtitle = Ship ? FString::Printf(TEXT("You are flying the %s. A ship bought here stands on the pad in her place, and she is laid up here with all aboard her."), *Ship->Class().Name) : FString();
	Page.Status = BooksStatus();
	const auto Card = [](FSpaceMenuRow& Row, const FSpaceShipClass& Kind)
	{
		Row.Glyph = TEXT("ship");
		Row.Detail.Title = Marque(Kind);
		Row.Detail.Kind = FString::Printf(TEXT("%s  ·  %s"), *Kind.Role, *Kind.Maker);
		Row.Detail.Glyph = TEXT("ship");
		Row.Detail.Body = Kind.What;
		int32 Guns = 0;
		int32 Turrets = 0;
		for (const FSpaceBaySpec& Bay : Kind.Bays)
		{
			Guns += Bay.Kind == ESpaceBay::Gun ? 1 : 0;
			Turrets += Bay.Kind == ESpaceBay::Turret ? 1 : 0;
		}
		Row.Detail.Stat(TEXT("Hull"), FString::Printf(TEXT("%.0f"), Kind.HullPoints), Kind.HullPoints / 400.0);
		Row.Detail.Stat(TEXT("Shields"), FString::Printf(TEXT("%.0f"), Kind.ShieldPoints), Kind.ShieldPoints / 400.0);
		Row.Detail.Stat(TEXT("Speed"), FString::Printf(TEXT("x%.2f"), Kind.Speed), Kind.Speed / 1.5);
		Row.Detail.Stat(TEXT("Turning"), FString::Printf(TEXT("x%.2f"), Kind.TurnRate.Y / 1.15), Kind.TurnRate.Y / 1.15 / 1.6);
		Row.Detail.Stat(TEXT("Hold"), FString::Printf(TEXT("%.0f t"), Kind.HoldKg / 1000.0), Kind.HoldKg / 100000.0);
		Row.Detail.Stat(TEXT("Guns and turrets"), FString::Printf(TEXT("%d and %d"), Guns, Turrets));
		Row.Detail.Stat(TEXT("Berths for crew"), FString::FromInt(Kind.Berths));
	};
	Page.Heading(TEXT("built here"), TEXT("kind"), TEXT("price"));
	for (const FSpaceShipClass& Kind : SpaceShips::Classes())
	{
		const FString Id = Kind.Id;
		const FString Why = CannotBuyShip(Place, Id);
		const bool bMine = Ship && Ship->Class().Id == Id;
		if (!bMine && Superseded(Kind)) { continue; }
		FSpaceMenuRow& Row = Page.Add(bMine && Superseded(Kind) ? Marque(Kind) + TEXT(", older make") : Marque(Kind), Kind.Role, bMine ? FString(TEXT("FLYING")) : Cr(ShipPrice(Place, Id)));
		Card(Row, Kind);
		Row.Colour = bMine ? Amber : Why.IsEmpty() ? Glass : Dim;
		Row.Hint = bMine ? FString(TEXT("the ship you are flying")) : Why.IsEmpty() ? FString(TEXT("Enter buys her")) : Why;
		if (Why.IsEmpty())
		{
			Row.Act = [this, Place, Id]() { BuyShip(Place, Id); };
		}
	}
	if (Ship && Ship->Class().DeckBays.Num() > 0 && SpaceShips::Has(TEXT("shrike")))
	{
		// A carrier's own fighters, for her flight deck.
		const int32 Bays = Ship->Class().DeckBays.Num();
		const int32 Price = ShipPrice(Place, TEXT("shrike"));
		Page.Heading(TEXT("for the flight deck"), TEXT("aboard"), TEXT("price"));
		FSpaceMenuRow& Row = Page.Add(TEXT("Shrike, stowed on the deck"), FString::Printf(TEXT("%d of %d bays"), DeckFighters, Bays), DeckFighters < Bays ? Cr(Price) : FString(TEXT("deck full")));
		Card(Row, SpaceShips::Class(TEXT("shrike")));
		Row.Colour = DeckFighters < Bays && Price <= Economy.Credits() ? Glass : Dim;
		Row.Hint = DeckFighters >= Bays ? TEXT("every bay has a fighter in it") : Price > Economy.Credits() ? TEXT("more than you have")
			: TEXT("flown by a pilot of your crew: H from the helm sends them out and calls them home");
		if (DeckFighters < Bays)
		{
			Row.Act = [this, Place]() { BuyDeckFighter(Place); };
		}
	}
	if (LaidUp.Num() > 0)
	{
		Page.Heading(TEXT("yours, laid up"), TEXT("where"), TEXT(""));
		for (int32 Index = 0; Index < LaidUp.Num(); ++Index)
		{
			const FKeptShip& Kept = LaidUp[Index];
			const FSpaceShipClass& Kind = SpaceShips::Class(Kept.Class);
			const bool bHere = Kept.Place == Place;
			FSpaceMenuRow& Row = Page.Add(Kind.Name, System.Place(Kept.Place).Name, bHere ? TEXT("bring her out") : TEXT("not here"));
			Card(Row, Kind);
			Row.Detail.Stat(TEXT("Hull as she lies"), FString::Printf(TEXT("%.0f%%"), Kept.Hull * 100.0), Kept.Hull).Colour = Health(Kept.Hull);
			Row.Colour = bHere ? Amber : Dim;
			Row.Hint = bHere ? TEXT("Enter puts her on the pad, and lays up the ship you are flying") : TEXT("she can be brought out at the port where she lies");
			if (bHere)
			{
				Row.Act = [this, Index]() { BringOut(Index); };
			}
			// A fighter can be flown on the wing by one of the crew's pilots.
			if (Kind.Size <= 1)
			{
				const FString Free = FreePilot();
				const bool bManned = !Kept.Pilot.IsEmpty();
				FSpaceMenuRow& Wing = Page.Add(bManned ? FString::Printf(TEXT("    %s flies her on your wing"), *Kept.Pilot) : FString(TEXT("    Put a pilot in her, to fly on your wing")), FString(),
					bManned ? FString(TEXT("stand them down")) : Free.IsEmpty() ? FString(TEXT("no pilot free")) : Free);
				Wing.Glyph = TEXT("person");
				Wing.Colour = bManned ? Amber : !Free.IsEmpty() ? Glass : Dim;
				Wing.Hint = bManned ? TEXT("she takes off when you do, keeps station on you, and fights what comes for you; lock a hostile (R) and she takes it first")
					: Free.IsEmpty() ? TEXT("bars have pilots looking for a berth") : TEXT("Enter gives her to them: she follows you from port to port");
				if (bManned)
				{
					Wing.Act = [this, Index]() { SetWingPilot(Index, FString()); };
				}
				else if (!Free.IsEmpty())
				{
					Wing.Act = [this, Index, Free]() { SetWingPilot(Index, Free); };
				}
			}
		}
	}
	Page.Add(TEXT("Back")).Act = [this]() { MenuStack.Back(); };
}

void ASpaceGameMode::StoresPage(FSpaceMenuPage& Page, const int32 Place)
{
	Page.Title = System.Place(Place).Name + TEXT("  STORES");
	Page.Glyph = TEXT("box");
	Page.Subtitle = FString::Printf(TEXT("Bought into your own pack: %s of %s carried."), *SpaceItems::MassText(PlayerPack.MassKg()), *SpaceItems::MassText(PlayerPack.CapacityKg));
	Page.Status = BooksStatus();
	Page.SideKeys = TEXT("sell / buy one");
	const ESpaceFaction Owner = Factions.Owner(Place);
	const int32 Sold = Factions.GradeSold(Owner);
	Page.Heading(TEXT("item"), TEXT("carried"), TEXT("buy       sell"));
	for (int32 Item = 0; Item < SpaceItems::Num(); ++Item)
	{
		const FSpaceItemType& Type = SpaceItems::Type(Item);
		if (Type.Kind == ESpaceItemKind::Commodity || Type.Kind == ESpaceItemKind::Component)
		{
			continue;
		}
		const bool bStocked = Type.Kind != ESpaceItemKind::Valuable && Type.Grade <= Sold;
		const int32 Have = PlayerPack.Count(Item);
		if (!bStocked && Have == 0)
		{
			continue;
		}
		const int32 Buy = FMath::CeilToInt32(Type.Price * 1.1 * Factions.BuyFactor(Owner));
		// (What is carried sells for what the worst of it is worth.)
		int32 Worst = -1;
		for (int32 Index = 0; Index < PlayerPack.Num(); ++Index)
		{
			const FSpaceStack& Stack = PlayerPack.Stacks()[Index];
			if (Stack.Type == Item && (Worst < 0 || Stack.Condition < PlayerPack.Stacks()[Worst].Condition))
			{
				Worst = Index;
			}
		}
		const int32 Sell = Worst >= 0 ? FMath::FloorToInt32(SpaceItems::Worth(PlayerPack.Stacks()[Worst]) * 0.7 * Factions.SellFactor(Owner)) : 0;
		FSpaceMenuRow& Row = Page.Add(Type.Name, Have > 0 ? FString::FromInt(Have) : FString(), FString::Printf(TEXT("%5s     %5s"), bStocked ? *FString::FromInt(Buy) : TEXT("-"),
			Have > 0 ? *FString::FromInt(Sell) : TEXT("-")));
		Row.Glyph = Type.Glyph;
		Row.Colour = Have > 0 ? Amber : Buy <= Economy.Credits() ? Glass : Dim;
		Row.Hint = bStocked ? (Buy > Economy.Credits() ? TEXT("more than you have") : TEXT("")) : TEXT("they will buy it, but do not stock it");
		Row.Detail = Worst >= 0 ? ItemCard(PlayerPack.Stacks()[Worst]) : ItemCard(Item);
		if (bStocked)
		{
			Row.ActRight = [this, Item, Buy]()
			{
				if (PlayerPack.Fits(Item) > 0 && Economy.Spend(Buy))
				{
					PlayerPack.Add(Item, 1);
				}
			};
		}
		if (Have > 0)
		{
			Row.ActLeft = [this, Item, Sell]()
			{
				if (PlayerPack.Remove(Item, 1) > 0)
				{
					Economy.Pay(Sell);
				}
			};
		}
	}
}

void ASpaceGameMode::CrewPage(FSpaceMenuPage& Page, const int32 Place)
{
	Page.Glyph = TEXT("person");
	Page.Subtitle = FString::Printf(TEXT("%d berths aboard, %d taken. Wages fall due at the turn of each day, and nobody works unpaid."), Economy.BerthCount(), Economy.Crew().Num());
	const auto Card = [](FSpaceMenuRow& Row, const FSpaceCrew& Each)
	{
		Row.Glyph = TEXT("person");
		Row.Detail.Title = Each.Name;
		Row.Detail.Kind = FSpaceEconomy::RoleName(Each.Role);
		Row.Detail.Glyph = TEXT("person");
		Row.Detail.Body = FString::Printf(TEXT("%s."), *FString(FSpaceEconomy::RoleWhat(Each.Role)).Left(1).ToUpper().Append(FString(FSpaceEconomy::RoleWhat(Each.Role)).Mid(1)));
		Row.Detail.Stat(TEXT("Skill"), Grade(Each.Skill), Each.Skill / 3.0);
		Row.Detail.Stat(TEXT("To sign on"), Cr(Each.Fee)).Colour = Amber;
		Row.Detail.Stat(TEXT("Wage a day"), Cr(Each.Wage)).Colour = Amber;
	};
	Page.Heading(TEXT("looking for a berth"), TEXT("to sign on"), TEXT("a day"));
	for (const FSpaceCrew* Each : Economy.ForHire(Place))
	{
		const FString Name = Each->Name;
		FSpaceMenuRow& Row = Page.Add(FString::Printf(TEXT("%s   %s, %s"), *Each->Name, FSpaceEconomy::RoleName(Each->Role), *Grade(Each->Skill).ToLower()), Cr(Each->Fee), Cr(Each->Wage));
		Card(Row, *Each);
		const bool bBerth = Economy.Crew().Num() < Economy.BerthCount();
		Row.Hint = !bBerth ? TEXT("no berth free") : Each->Fee > Economy.Credits() ? TEXT("more than you have") : TEXT("Enter signs them on");
		Row.Colour = Each->Fee <= Economy.Credits() && bBerth ? Glass : Dim;
		Row.Act = [this, Place, Name]()
		{
			if (Economy.Hire(Place, Name))
			{
				Announce(Name + TEXT(" HAS SIGNED ON"));
			}
		};
	}
	if (Economy.Crew().Num() > 0)
	{
		Page.Heading(TEXT("aboard"), TEXT("morale"), TEXT("a day"));
		{
			const double Days = Economy.StoresDays();
			FSpaceMenuRow& Stores = Page.Add(TEXT("Their keep"), Days > 1.0e5 ? FString() : FString::Printf(TEXT("%.0f days of food and water in the hold"), FMath::Floor(Days)),
				FString::Printf(TEXT("%.1f t each"), Economy.Crew().Num() * FSpaceEconomy::CrewStoresPerDay / 100.0));
			Stores.Glyph = TEXT("food");
			Stores.Colour = Days < 2.0 ? Fault : Glass;
			Stores.Hint = TEXT("the crew eat produce and drink water from the hold each day; going without sours them, and soured enough they leave");
		}
		for (const FSpaceCrew& Each : Economy.Crew())
		{
			const FString Name = Each.Name;
			FSpaceMenuRow& Row = Page.Add(FString::Printf(TEXT("%s   %s %s"), *Each.Name, FSpaceEconomy::RoleName(Each.Role), *Grade(Each.Skill).ToLower()),
				Each.Morale > 60.0 ? FString(TEXT("content")) : Each.Morale > 30.0 ? FString(TEXT("grumbling")) : FString(TEXT("sour: works worse")), Cr(Each.Wage));
			Card(Row, Each);
			Row.Colour = Each.Morale < 30.0 ? Fault : Amber;
			Row.Meter = Each.Morale / 100.0;
			Row.Hint = FString::Printf(TEXT("%s. Paid and fed they are content; below 30 they work a step worse, below 12 they leave. Enter pays them off and puts them ashore"),
				*FString(FSpaceEconomy::ConscienceName(Each.Conscience)).Left(1).ToUpper().Append(FString(FSpaceEconomy::ConscienceName(Each.Conscience)).Mid(1)));
			Row.Act = [this, Name]() { Economy.Dismiss(Name); };
		}
	}
}

// --- factions ---------------------------------------------------------------------------------

void ASpaceGameMode::StandingPage(FSpaceMenuPage& Page)
{
	Page.Glyph = TEXT("star");
	Page.Subtitle = Factions.Member() < ESpaceFaction::Count ? FString::Printf(TEXT("%s of the %s  ·  merit %d%s"), *Factions.Title(), FSpaceFactions::Info(Factions.Member()).Name, Factions.Merit(),
		Factions.MeritForNext() > 0 ? *FString::Printf(TEXT(" of %d for the next rank"), Factions.MeritForNext()) : TEXT("")) : FString(TEXT("Sworn to nobody. What you do for or against one is felt by the rest."));
	Page.Heading(TEXT("faction"), TEXT("they hold you"), TEXT("standing"));
	TArray<int32> FactionOfRow;
	FactionOfRow.Init(-1, Page.Rows.Num());
	for (int32 Index = 0; Index <= static_cast<int32>(ESpaceFaction::Commonwealth); ++Index)
	{
		const ESpaceFaction Which = static_cast<ESpaceFaction>(Index);
		const FSpaceFactionInfo& Info = FSpaceFactions::Info(Which);
		FSpaceMenuRow& Row = Page.Add(Info.Name, FSpaceFactions::StandingName(Factions.Tier(Which)), FString::Printf(TEXT("%+d"), Factions.Standing(Which)));
		Row.Glyph = Info.Emblem;
		Row.Colour = Info.Colour;
		Row.Meter = (Factions.Standing(Which) + 100) / 200.0;
		Row.MeterColour = Info.Colour;
		Row.Hint = Info.What;
		Row.Act = [this, Which]() { MenuStack.Push([this, Which](FSpaceMenuPage& Next) { FactionPage(Next, Which, -1); Next.Status = BooksStatus(); }); };
		FactionOfRow.Add(Index);
	}
	Page.Art = [this, FactionOfRow](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, const int32 Cursor)
	{
		if (FactionOfRow.IsValidIndex(Cursor) && FactionOfRow[Cursor] >= 0)
		{
			DrawFaction(Paint, Factions, static_cast<ESpaceFaction>(FactionOfRow[Cursor]), X, Y, W, H);
		}
	};
}

void ASpaceGameMode::FactionPage(FSpaceMenuPage& Page, const ESpaceFaction Which, const int32 Place)
{
	const FSpaceFactionInfo& Info = FSpaceFactions::Info(Which);
	Page.Title = Info.Name;
	Page.Glyph = Info.Emblem;
	Page.Subtitle = FString::Printf(TEXT("%s  ·  they hold you %s (%+d)"), Info.What, FSpaceFactions::StandingName(Factions.Tier(Which)), Factions.Standing(Which));
	Page.Heading(TEXT("how they deal with you"));
	Page.Add(TEXT("Service at their places"), FString(), Factions.Serves(Which) ? TEXT("yes") : TEXT("refused")).Colour = Dim;
	Page.Add(TEXT("Prices"), FString(), FString::Printf(TEXT("you pay x%.2f, are paid x%.2f"), Factions.BuyFactor(Which), Factions.SellFactor(Which))).Colour = Dim;
	Page.Add(TEXT("Best grade of goods sold to you"), FString(), FString::FromInt(Factions.GradeSold(Which))).Colour = Dim;
	Page.Add(TEXT("Their ships and guards"), FString(), Factions.AttacksOnSight(Which) ? TEXT("fire on sight") : TEXT("leave you be")).Colour = Factions.AttacksOnSight(Which) ? Red : Dim;
	// What they would have done, for those they think well enough of.
	WorkRows(Page, Which);
	// Who is who here, from the top.
	if (Place >= 0)
	{
		Page.Heading(TEXT("who is who here"), TEXT("rank"), TEXT("thinks of you"));
		TArray<const FSpacePerson*> Here;
		for (const FSpacePerson& Each : Factions.People())
		{
			if (Each.Place == Place && Each.Faction == Which)
			{
				Here.Add(&Each);
			}
		}
		Here.Sort([](const FSpacePerson& A, const FSpacePerson& B) { return A.Rank > B.Rank; });
		for (const FSpacePerson* Each : Here)
		{
			const FSpacePerson* Boss = Factions.Boss(*Each);
			const int32 Id = Each->Id;
			FSpaceMenuRow& Row = Page.Add(FString::Printf(TEXT("%s%s"), *Each->Name, Each->bAlive ? TEXT("") : TEXT("  (dead)")), Factions.RankName(*Each), FSpaceFactions::StandingName(Factions.AttitudeTier(*Each)));
			Row.Glyph = Each->bLeader ? Info.Emblem : TEXT("person");
			Row.Colour = !Each->bAlive ? Dim : Each->bLeader ? Amber : Glass;
			Row.Hint = Boss ? FString::Printf(TEXT("answers to %s"), *Boss->Name) : FString(TEXT("answers to nobody here"));
			if (Each->bAlive)
			{
				Row.Act = [this, Id]() { MenuStack.Push([this, Id](FSpaceMenuPage& Next) { TalkPage(Next, Id); }); };
			}
		}
	}
	// Joining, and leaving.
	Page.Heading(TEXT("membership"));
	if (Factions.Member() == Which)
	{
		FSpaceMenuRow& Mine = Page.Add(FString::Printf(TEXT("You are %s"), *Factions.Title()), FString::Printf(TEXT("merit %d%s"), Factions.Merit(), Factions.MeritForNext() > 0 ? *FString::Printf(TEXT(" / %d"), Factions.MeritForNext()) : TEXT("")),
			FString::Printf(TEXT("stipend %s a day"), *Cr(Factions.Stipend())));
		Mine.Colour = Amber;
		if (Factions.MeritForNext() > 0)
		{
			Mine.Meter = static_cast<double>(Factions.Merit()) / Factions.MeritForNext();
			Mine.MeterColour = Amber;
		}
		FSpaceMenuRow& Go = Page.Add(TEXT("Resign"));
		Go.Hint = TEXT("they will not thank you for it");
		Go.Act = [this]() { Factions.Leave(); };
	}
	else
	{
		const FString Why = Factions.CannotJoin(Which);
		FSpaceMenuRow& Join = Page.Add(FString::Printf(TEXT("Swear to the %s"), Info.Name), FString(), FString::Printf(TEXT("as %s"), Info.Titles[0]));
		Join.Colour = Why.IsEmpty() ? Glass : Dim;
		Join.Hint = Why.IsEmpty() ? FString(TEXT("rank brings a stipend, better prices and their better goods; those at odds with them will think the less of you")) : Why;
		if (Why.IsEmpty() && (Place < 0 || Factions.Owner(Place) == Which))
		{
			Join.Act = [this, Which]() { Factions.Join(Which); };
		}
		else if (Why.IsEmpty())
		{
			Join.Hint = TEXT("it is done at one of their own places");
		}
	}
	Page.Art = [this, Which](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, int32) { DrawFaction(Paint, Factions, Which, X, Y, W, H); };
}

void ASpaceGameMode::WorkRows(FSpaceMenuPage& Page, const ESpaceFaction Which)
{
	Factions.OfferWork([this](const int32 Place) { return System.Place(Place).Name; });
	static const TCHAR* Glyphs[] = {TEXT("kite"), TEXT("lock"), TEXT("box"), TEXT("person")};
	static const TCHAR* Kinds[] = {TEXT("strike"), TEXT("dispatch"), TEXT("procurement"), TEXT("warrant")};
	bool bAny = false;
	for (const FSpaceCommission& Each : Factions.Commissions())
	{
		if (Which == ESpaceFaction::None ? !Each.bTaken : Each.For != Which)
		{
			continue;
		}
		if (!bAny)
		{
			Page.Heading(Which == ESpaceFaction::None ? TEXT("work for the factions") : TEXT("work they have"), TEXT("state"), TEXT("pays"));
			bAny = true;
		}
		const FSpaceFactionInfo& Info = FSpaceFactions::Info(Each.For);
		const FString Why = Factions.CannotTake(Each);
		const FString State = Each.bTaken ? (Each.Count > 1 ? FString::Printf(TEXT("%d of %d"), Each.Done, Each.Count) : FString(TEXT("in hand"))) : Why.IsEmpty() ? FString(TEXT("offered")) : FString(TEXT("not for you yet"));
		FSpaceMenuRow& Row = Page.Add(Which == ESpaceFaction::None ? FString::Printf(TEXT("%s: %s"), Info.Short, *Each.Title) : Each.Title, State, TEXT("+") + Cr(Each.Pay));
		Row.Glyph = Glyphs[static_cast<int32>(Each.Kind)];
		Row.Colour = Each.bTaken ? Amber : Why.IsEmpty() ? Glass : Dim;
		Row.Hint = Each.bTaken ? FString(TEXT("in hand: Enter for what is left to do")) : Why.IsEmpty() ? FString(TEXT("Enter to hear it out")) : Why;
		if (Each.bTaken && Each.Count > 1)
		{
			Row.Meter = static_cast<double>(Each.Done) / Each.Count;
			Row.MeterColour = Amber;
		}
		Row.Detail.Title = Each.Title;
		Row.Detail.Kind = FString::Printf(TEXT("%s  ·  %s"), *FString(Info.Short).ToUpper(), Kinds[static_cast<int32>(Each.Kind)]);
		Row.Detail.Glyph = Row.Glyph;
		Row.Detail.Body = Each.Brief;
		Row.Detail.Accent = Info.Colour;
		Row.Detail.Stat(TEXT("Pays"), Cr(Each.Pay)).Colour = Amber;
		Row.Detail.Stat(TEXT("Standing"), FString::Printf(TEXT("%+.0f with the %s"), Each.Standing, Info.Short));
		if (Each.Place >= 0)
		{
			Row.Detail.Stat(Each.Kind == FSpaceCommission::EKind::Mark ? TEXT("Where they are") : TEXT("Where"), System.Place(Each.Place).Name);
		}
		if (Each.Count > 1)
		{
			Row.Detail.Stat(TEXT("Done"), FString::Printf(TEXT("%d of %d"), Each.Done, Each.Count), static_cast<double>(Each.Done) / Each.Count);
		}
		const int32 Id = Each.Id;
		Row.Act = [this, Id]() { MenuStack.Push([this, Id](FSpaceMenuPage& Next) { CommissionPage(Next, Id); }); };
	}
}

void ASpaceGameMode::CommissionPage(FSpaceMenuPage& Page, const int32 Id)
{
	Page.Status = BooksStatus();
	const FSpaceCommission* Each = Factions.Commission(Id);
	if (!Each)
	{
		Page.Title = TEXT("Done");
		Page.Glyph = TEXT("jobs");
		Page.Subtitle = TEXT("That is finished with.");
		Page.Add(TEXT("Back")).Act = [this]() { MenuStack.Back(); };
		return;
	}
	const FSpaceFactionInfo& Info = FSpaceFactions::Info(Each->For);
	const ESpaceFaction For = Each->For;
	Page.Title = Each->Title;
	Page.Glyph = Info.Emblem;
	Page.Accent = Info.Colour;
	Page.Subtitle = Each->Brief;
	Page.Heading(TEXT("terms"));
	Page.Add(TEXT("For"), FString(), Info.Name).Colour = Dim;
	Page.Add(TEXT("Pays"), FString(), Cr(Each->Pay)).Colour = Dim;
	Page.Add(TEXT("Their regard"), FString(), FString::Printf(TEXT("%+.0f%s"), Each->Standing, Factions.Member() == For ? TEXT(", and merit with it") : TEXT(""))).Colour = Dim;
	if (Each->Count > 1 || Each->Kind == FSpaceCommission::EKind::Procure)
	{
		FSpaceMenuRow& Got = Page.Add(Each->Kind == FSpaceCommission::EKind::Strike ? TEXT("Destroyed") : TEXT("Brought"), FString(), FString::Printf(TEXT("%d of %d"), Each->Done, Each->Count));
		Got.Colour = Dim;
		Got.Meter = static_cast<double>(Each->Done) / FMath::Max(Each->Count, 1);
		Got.MeterColour = Amber;
	}
	Page.Heading(TEXT("what to do"));
	const int32 Docked = DockedPlace();
	if (!Each->bTaken)
	{
		const FString Why = Factions.CannotTake(*Each);
		// Work is taken where they are: at one of their own places (the Red Kites keep no office).
		const bool bThere = For == ESpaceFaction::Kites || (Docked >= 0 && Factions.Owner(Docked) == For);
		FSpaceMenuRow& Take = Page.Add(TEXT("Take it"));
		Take.Glyph = TEXT("jobs");
		Take.Colour = Why.IsEmpty() && bThere ? Amber : Dim;
		Take.Hint = !Why.IsEmpty() ? Why : bThere ? FString(Each->Kind == FSpaceCommission::EKind::Dispatch ? TEXT("the dispatch goes in your pack") : TEXT("it is yours until it is done or given up"))
			: FString::Printf(TEXT("it is given out at the %s's own places"), Info.Short);
		if (Why.IsEmpty() && bThere)
		{
			Take.Act = [this, Id]()
			{
				if (!Factions.TakeWork(Id, PlayerPack))
				{
					Announce(TEXT("NO ROOM IN YOUR PACK FOR IT"));
				}
			};
		}
	}
	else
	{
		if (Each->Kind == FSpaceCommission::EKind::Procure)
		{
			const int32 Have = PlayerPack.Count(Each->Item) + Economy.Hold().Count(Each->Item);
			const bool bThere = Docked == Each->Place || (Each->For == ESpaceFaction::Kites && Walker && !Walker->IsAboard());
			FSpaceMenuRow& Give = Page.Add(FString::Printf(TEXT("Hand over %s"), *SpaceItems::Type(Each->Item).Name.ToLower()), FString(), FString::Printf(TEXT("you have %d"), Have));
			Give.Glyph = TEXT("box");
			Give.Colour = bThere && Have > 0 ? Amber : Dim;
			Give.Hint = bThere ? (Have > 0 ? FString(TEXT("from your pack and the hold")) : FString(TEXT("you have none to give"))) : FString::Printf(TEXT("it is wanted at %s"), *System.Place(Each->Place).Name);
			if (bThere && Have > 0)
			{
				Give.Act = [this, Id]() { Factions.Deliver(Id, PlayerPack, Economy.Hold()); };
			}
		}
		else if (Each->Kind == FSpaceCommission::EKind::Dispatch)
		{
			const FSpacePerson* To = Factions.Leader(Each->Place);
			Page.Add(FString::Printf(TEXT("Find %s at %s, and put it in their hand"), To ? *To->Name : TEXT("whoever leads there"), *System.Place(Each->Place).Name)).Colour = Dim;
		}
		else if (Each->Kind == FSpaceCommission::EKind::Mark)
		{
			const FSpacePerson* Who = Factions.Leader(Each->Place);
			Page.Add(FString::Printf(TEXT("%s is at %s"), Who ? *Who->Name : TEXT("Their leader"), *System.Place(Each->Place).Name)).Colour = Dim;
		}
		else
		{
			Page.Add(FString::Printf(TEXT("%d more ships of the %s"), Each->Count - Each->Done, FSpaceFactions::Info(Each->Against).Name)).Colour = Dim;
		}
		FSpaceMenuRow& Drop = Page.Add(TEXT("Give it up"));
		Drop.Hint = TEXT("they will think the less of you");
		Drop.Act = [this, Id]() { Factions.DropWork(Id, PlayerPack); };
	}
	Page.Add(TEXT("Back")).Act = [this]() { MenuStack.Back(); };
	Page.Art = [this, For](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, int32) { DrawFaction(Paint, Factions, For, X, Y, W, H); };
}

// --- the pilot's own books --------------------------------------------------------------------

void ASpaceGameMode::OpenLedger()
{
	MenuOpenedFrame = GFrameCounter;
	MenuStack.Open([this](FSpaceMenuPage& Page) { BooksPage(Page); });
}

// --- the news, as someone tells it -------------------------------------------------------------

void ASpaceGameMode::NewsPage(FSpaceMenuPage& Page, const int32 PersonId)
{
	const FSpacePerson* Who = Factions.Person(PersonId);
	Page.Title = TEXT("The news");
	Page.Subtitle = Who ? FString::Printf(TEXT("as %s tells it"), *Who->Name) : FString();
	Page.Glyph = TEXT("person");
	Page.Status = BooksStatus();
	const TArray<FSpaceNews>& Heard = Factions.Heard();
	if (Heard.IsEmpty())
	{
		Page.Add(TEXT("\"Nothing worth the telling. Ask me again in a day or two.\"")).Colour = InkDim;
	}
	for (int32 Index = Heard.Num() - 1; Index >= 0; --Index)
	{
		const FSpaceNews& Item = Heard[Index];
		const double Hours = FMath::Max(Economy.Now() - Item.At, 0.0) / (FSpaceEconomy::DaySeconds / 24.0);
		const FString Ago = Hours < 1.0 ? FString(TEXT("this hour")) : Hours < 24.0 ? FString::Printf(TEXT("%.0f h ago"), Hours) : FString::Printf(TEXT("%.0f days ago"), Hours / 24.0);
		FSpaceMenuRow& Row = Page.Add(Item.Line, FString(), Ago);
		Row.Colour = Item.bPlayers ? Caution : InkDim;
		Row.Glyph = Item.bPlayers ? TEXT("star") : TEXT("dot");
		if (Item.bPlayers)
		{
			Row.Hint = TEXT("Your own doing. They may or may not know it was you.");
		}
	}
	Page.Add(TEXT("Enough of that")).Act = [this]() { MenuStack.Back(); };
}

// --- the Escape menu ---------------------------------------------------------------------------

void ASpaceGameMode::OpenPause()
{
	MenuOpenedFrame = GFrameCounter;
	bPaused = true;
	// (As near stopped as the engine will go: the menu itself runs on the clock on the wall.)
	GetWorldSettings()->SetTimeDilation(0.0001f);
	MenuStack.Open([this](FSpaceMenuPage& Page) { PausePage(Page); });
}

/** Whose work is in the game under a licence that asks to be named (CREDITS.md has the whole list, with the free ones). */
static void CreditsPage(FSpaceMenuPage& Page)
{
	Page.Title = TEXT("Credits");
	Page.Subtitle = TEXT("Work by others in this game, with our thanks.");
	Page.Glyph = TEXT("part");
	const auto Thank = [&Page](const TCHAR* What, const TCHAR* Who, const TCHAR* Terms, const TCHAR* Body)
	{
		FSpaceMenuRow& Row = Page.Add(What, FString(), Who);
		Row.Detail.Title = What;
		Row.Detail.Kind = Terms;
		Row.Detail.Glyph = TEXT("part");
		Row.Detail.Body = Body;
	};
	Thank(TEXT("Ways of walking"), TEXT("Ian Mason"), TEXT("CC BY 4.0"),
		TEXT("The 100STYLE Dataset - Ian Mason. By Ian Mason, Sebastian Starke and Taku Komura, zenodo.org/records/8127870. Changed: fitted to our people and cut to loops. creativecommons.org/licenses/by/4.0"));
	Thank(TEXT("Getting up off the ground"), TEXT("Carnegie Mellon University"), TEXT("Free to use"),
		TEXT("Some of the data used in this project was obtained from mocap.cs.cmu.edu. The database was created with funding from NSF EIA-0196217."));
	Thank(TEXT("The stars"), TEXT("NASA, ESA"), TEXT("Public domain"),
		TEXT("NASA/Goddard Space Flight Center Scientific Visualization Studio. Gaia DR2: ESA/Gaia/DPAC."));
	Thank(TEXT("Sun and planet pictures"), TEXT("Solar System Scope"), TEXT("CC BY 4.0"),
		TEXT("Textures by Solar System Scope, solarsystemscope.com/textures. Some are recoloured for worlds of our own. creativecommons.org/licenses/by/4.0"));
}

void ASpaceGameMode::PausePage(FSpaceMenuPage& Page)
{
	FSpaceOptions& Options = FSpaceOptions::Get();
	Page.Title = TEXT("Paused");
	Page.Subtitle = TEXT("The game stands still while this is open.");
	Page.Glyph = TEXT("part");
	Page.SideKeys = TEXT("less / more");
	Page.Add(TEXT("Back to the game")).Act = [this]() { MenuStack.Close(); };

	Page.Heading(TEXT("PICTURE"));
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Lighting"), FString(), FSpaceOptions::LightingName(Options.Detail));
		const auto Step = [&Options](const int32 By) { Options.Detail = FMath::Clamp(Options.Detail + By, 0, FSpaceOptions::Epic); Options.Apply(); };
		Row.ActLeft = [Step]() { Step(-1); };
		Row.ActRight = [Step]() { Step(1); };
		Row.Act = [&Options]() { Options.Detail = (Options.Detail + 1) % (FSpaceOptions::Epic + 1); Options.Apply(); };
		Row.Meter = static_cast<double>(Options.Detail) / FSpaceOptions::Epic;
		Row.Hint = TEXT("Adjust indirect lighting, reflections and shadows together.");
		Row.Detail.Title = FString::Printf(TEXT("Lighting · %s"), *FSpaceOptions::LightingName(Options.Detail));
		Row.Detail.Kind = TEXT("PICTURE");
		Row.Detail.Glyph = TEXT("part");
		Row.Detail.Body = TEXT("Uses Unreal Engine’s lighting settings. Epic gives the finest shadows and reflections. High and Epic use Lumen for indirect light.");
	}
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Picture size"), FString(), FString::Printf(TEXT("%d%%"), Options.RenderScale));
		const auto Step = [&Options](const int32 By) { Options.RenderScale = FMath::Clamp(Options.RenderScale + By, 50, 100); Options.Apply(); };
		Row.ActLeft = [Step]() { Step(-10); };
		Row.ActRight = [Step]() { Step(10); };
		Row.Meter = (Options.RenderScale - 50) / 50.0;
		Row.Hint = TEXT("How much of the window is really drawn. Smaller is faster, and a little softer.");
		Row.Detail.Title = FString::Printf(TEXT("Picture size: %d%%"), Options.RenderScale);
		Row.Detail.Kind = TEXT("PICTURE");
		Row.Detail.Glyph = TEXT("part");
		Row.Detail.Body = TEXT("At 100% the game renders every pixel in the window. Lower values use temporal upscaling and can make fine textures look softer.");
	}
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Reduce flashing"), FString(), Options.bReduceFlashing ? TEXT("on") : TEXT("off"));
		Row.Act = [&Options]() { Options.bReduceFlashing = !Options.bReduceFlashing; };
		Row.ActLeft = Row.Act;
		Row.ActRight = Row.Act;
		Row.Hint = TEXT("Lightning is only a slow, soft glow in the clouds.");
		Row.Detail.Title = FString::Printf(TEXT("Reduce flashing: %s"), Options.bReduceFlashing ? TEXT("on") : TEXT("off"));
		Row.Detail.Kind = TEXT("PICTURE");
		Row.Detail.Glyph = TEXT("part");
		Row.Detail.Body = TEXT("For anyone who is sensitive to flashing light. Storms keep their thunder, but no bolt is drawn and the clouds glow slowly.");
	}

	Page.Heading(TEXT("HANDLING"));
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Look speed"), FString(), FString::Printf(TEXT("x%.1f"), Options.LookSpeed));
		const auto Step = [&Options](const double By) { Options.LookSpeed = FMath::Clamp(FMath::RoundToDouble((Options.LookSpeed + By) * 10.0) / 10.0, 0.3, 2.5); };
		Row.ActLeft = [Step]() { Step(-0.1); };
		Row.ActRight = [Step]() { Step(0.1); };
		Row.Meter = (Options.LookSpeed - 0.3) / 2.2;
		Row.Hint = TEXT("How far the view turns for a move of the mouse.");
	}
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Mouse forward looks"), FString(), Options.bInvertLook ? TEXT("down") : TEXT("up"));
		Row.Act = [&Options]() { Options.bInvertLook = !Options.bInvertLook; };
		Row.ActLeft = Row.Act;
		Row.ActRight = Row.Act;
		Row.Hint = TEXT("Which way the nose or the eye goes when the mouse is pushed away from you.");
	}
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Field of view on foot"), FString(), FString::Printf(TEXT("%d°"), Options.View));
		const auto Step = [&Options](const int32 By) { Options.View = FMath::Clamp(Options.View + By, 60, 100); };
		Row.ActLeft = [Step]() { Step(-5); };
		Row.ActRight = [Step]() { Step(5); };
		Row.Meter = (Options.View - 60) / 40.0;
		Row.Hint = TEXT("How wide the eye sees. Wider shows more and bends the edges.");
	}
	Page.Add(TEXT("The keys"), FString(), TEXT(">")).Act = [this]() { MenuStack.Push([this](FSpaceMenuPage& Next) { KeysPage(Next); }); };

	Page.Heading(TEXT("game"));
	{
		const int32 Kept = SavedPlace;
		FSpaceMenuRow& Row = Page.Add(TEXT("Kept"), FString(), Kept >= 0 ? FString::Printf(TEXT("at %s"), *Spoken(Kept)) : FString(TEXT("not yet")));
		Row.Colour = InkDim;
		Row.Hint = TEXT("The game is kept each time you come into a port.");
	}
	Page.Add(TEXT("Credits"), FString(), TEXT(">")).Act = [this]() { MenuStack.Push([](FSpaceMenuPage& Next) { CreditsPage(Next); }); };
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Leave the game"));
		Row.Colour = Fault;
		Row.Act = []() { FSpaceOptions::Get().Save(); FPlatformMisc::RequestExit(false); };
		Row.Hint = TEXT("To the desktop. You begin again from the last port you came into.");
	}
}

void ASpaceGameMode::KeysPage(FSpaceMenuPage& Page)
{
	Page.Title = TEXT("The keys");
	Page.Glyph = TEXT("part");
	struct FKeyLine
	{
		const TCHAR* Key;
		const TCHAR* Does;
	};
	const auto List = [&Page](const TCHAR* Heading, const TArrayView<const FKeyLine> Lines)
	{
		Page.Heading(Heading);
		for (const FKeyLine& Line : Lines)
		{
			FSpaceMenuRow& Row = Page.Add(Line.Does, FString(), Line.Key);
			Row.Colour = Ink;
		}
	};
	static const FKeyLine Foot[] = {
		{TEXT("W A S D"), TEXT("Walk")}, {TEXT("Shift"), TEXT("Run")}, {TEXT("Space"), TEXT("Jump")}, {TEXT("Mouse"), TEXT("Look; the left button fires")},
		{TEXT("1  2  3"), TEXT("Empty hands, pistol, rifle")}, {TEXT("F"), TEXT("Use, talk, take a seat, pick up")}, {TEXT("V"), TEXT("The view from behind, or from the eye")},
		{TEXT("I"), TEXT("Ship and books: pack, hold, jobs, crew, standing")}};
	static const FKeyLine Stick[] = {
		{TEXT("W S"), TEXT("Thrust ahead and astern")}, {TEXT("A D"), TEXT("Thrust to the sides")}, {TEXT("Space  Ctrl"), TEXT("Thrust up and down")},
		{TEXT("Q E"), TEXT("Roll and bank into a turn in atmosphere")}, {TEXT("Mouse"), TEXT("Steer, left button to fire, hold right to look around")},
		{TEXT("Mouse 4"), TEXT("Hold for mouse stick. Move once to sustain a turn, release to centre.")},
		{TEXT("Backslash"), TEXT("Toggle mouse stick. In stick mode, Mouse 4 or look around to centre.")},
		{TEXT("Hold right + left click"), TEXT("Use a screen or switch. Release right to steer.")},
		{TEXT("Comma"), TEXT("Hold to look over your shoulder at the Wyvern navigator. Release to steer.")},
		{TEXT("/"), TEXT("Hide or restore flight hints and the wallet. Warnings stay visible.")},
		{TEXT("P"), TEXT("Restart main power and engines if switched off")},
		{TEXT("Wheel"), TEXT("Set speed limit. The blue band gives the tightest turns.")},
		{TEXT("Middle button"), TEXT("Hold forward speed or release. Reverse cancels hold.")},
		{TEXT("Left Alt"), TEXT("Brake and cancel speed hold, cruise or auto landing")},
		{TEXT("Hold Alt + move"), TEXT("With gear down and assist on, hover and lower gently near the ground.")},
		{TEXT("Shift"), TEXT("Boost while thrusting. Raise gear and close ramp first.")},
		{TEXT("V"), TEXT("Chase camera or cockpit")}, {TEXT("G"), TEXT("Landing gear")}, {TEXT("K"), TEXT("Boarding ramp")}, {TEXT("N"), TEXT("Cycle lights")},
		{TEXT("C"), TEXT("Cruise")}, {TEXT("J"), TEXT("Jump to the place the map is set on")}, {TEXT("M"), TEXT("The map (1 2 3 its views, Enter to set a course)")},
		{TEXT("L"), TEXT("Automatic landing at a nearby pad")}, {TEXT("Z"), TEXT("Toggle drift. Gravity and air resistance still apply.")},
		{TEXT("T"), TEXT("Next place")}, {TEXT("R"), TEXT("Next hostile ship")}, {TEXT("B"), TEXT("Guns or mining laser")},
		{TEXT("Arrows"), TEXT("Up for engines, left for guns, right for shields, down to balance")}, {TEXT("H"), TEXT("Launch or recall fighters on a carrier")},
		{TEXT("Enter"), TEXT("The port's services, landed at one")}, {TEXT("F"), TEXT("Out of the seat")}};
	static const FKeyLine Riding[] = {
		{TEXT("W S"), TEXT("On and back")}, {TEXT("A D"), TEXT("Steer")}, {TEXT("Shift"), TEXT("Boost")}, {TEXT("V"), TEXT("The view")}, {TEXT("F"), TEXT("Off the bike")}};
	static const FKeyLine Menus[] = {
		{TEXT("W S  or the wheel"), TEXT("Up and down a list")}, {TEXT("A D"), TEXT("Less and more: sell and buy")}, {TEXT("Enter  F"), TEXT("Choose")},
		{TEXT("Q E"), TEXT("The tab before, the tab after")}, {TEXT("Esc  Tab"), TEXT("Back")}};
	List(TEXT("ON FOOT"), Foot);
	List(TEXT("AT THE STICK"), Stick);
	List(TEXT("ON THE BIKE"), Riding);
	List(TEXT("IN A MENU"), Menus);
}

void ASpaceGameMode::BooksPage(FSpaceMenuPage& Page)
{
	Page.Tabs = {TEXT("Ship"), TEXT("Pack"), TEXT("Hold"), TEXT("Jobs"), TEXT("Crew"), TEXT("Skills"), TEXT("Standing"), TEXT("World"), TEXT("Contacts"), TEXT("Log")};
	BooksTab = FMath::Clamp(BooksTab, 0, Page.Tabs.Num() - 1);
	switch (BooksTab)
	{
	case 0: SystemsPage(Page); break;
	case 1: PackPage(Page); break;
	case 2: HoldPage(Page); break;
	case 3: TakenPage(Page); break;
	case 4: AboardPage(Page); break;
	case 5: SkillsPage(Page); break;
	case 6: StandingPage(Page); break;
	case 7: WorldPage(Page); break;
	case 8: ContactsPage(Page); break;
	default: SpaceLog::Page(Page, *this); break;
	}
	Page.Title = BooksTab == 0 && Ship ? Ship->Class().Name : Page.Tabs[BooksTab];
	Page.Status = BooksStatus();
	Page.Tab = BooksTab;
	Page.OnTab = [this](const int32 Tab) { BooksTab = Tab; };
}

void ASpaceGameMode::LedgerPage(FSpaceMenuPage& Page)
{
	BooksPage(Page);
}

void ASpaceGameMode::SystemsPage(FSpaceMenuPage& Page)
{
	Page.Glyph = TEXT("ship");
	if (!Ship)
	{
		Page.Subtitle = TEXT("No ship.");
		return;
	}
	FSpaceShipSystems& Machinery = Ship->Machinery();
	// (One sentence of what she is; her figures stand on the plan beside.)
	FString Rest;
	if (!Ship->Class().What.Split(TEXT(". "), &Page.Subtitle, &Rest)) { Page.Subtitle = Ship->Class().What; }
	else { Page.Subtitle += TEXT("."); }
	TArray<int32> BayOfRow;
	TArray<int32> LineOfRow;
	const auto Pad = [&]() { BayOfRow.SetNum(Page.Rows.Num()); LineOfRow.SetNum(Page.Rows.Num()); BayOfRow.Last() = -1; LineOfRow.Last() = -1; };
	Page.Heading(TEXT("bays"), TEXT("fitted"), TEXT("health"));
	Pad();
	for (int32 Index = 0; Index < Machinery.Bays().Num(); ++Index)
	{
		const FSpaceBay& Slot = Machinery.Bays()[Index];
		FSpaceMenuRow& Row = Page.Add(Slot.Name, Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Name + (Slot.bOn ? TEXT("") : TEXT("  (off)")) : FString(TEXT("empty")),
			!Slot.IsFitted() ? FString(TEXT("-")) : Slot.IsFailed() ? FString(TEXT("FAILED")) : Percent(Slot.Health));
		Row.Glyph = Slot.IsFitted() ? SpaceItems::Type(Slot.Item).Glyph : FString(TEXT("box"));
		Row.Colour = !Slot.IsFitted() ? Dim : Slot.IsFailed() ? Red : Slot.Health < 0.6f ? Amber : Glass;
		if (Slot.IsFitted())
		{
			Row.Meter = Slot.Health;
			Row.MeterColour = Health(Slot.Health);
			// Anything but the plant can be switched off to leave more for the rest.
			if (Slot.Kind != ESpaceBay::PowerPlant)
			{
				Row.Hint = Slot.bOn ? TEXT("Enter switches it off: what it drew goes to the rest") : TEXT("Enter switches it on");
				Row.Act = [this, Index]()
				{
					FSpaceBay& Bay = Ship->Machinery().Bays()[Index];
					Bay.bOn = !Bay.bOn;
					Ship->Machinery().Tick(0.0, FSpaceShipSystems::FLoad());
				};
			}
			else
			{
				Row.Hint = TEXT("the plant feeds everything else");
				Row.Detail = FSpaceMenuDetail();
				Row.Act = []() {};
			}
		}
		else
		{
			// A spare in the hold that fits can be put in by hand, on the ground.
			for (int32 Stack = 0; Stack < Economy.Hold().Num(); ++Stack)
			{
				const FSpaceStack Spare = Economy.Hold().Stacks()[Stack];
				if (Machinery.Fits(Index, Spare.Type))
				{
					Row.Hint = Ship->IsLanded() ? FString::Printf(TEXT("Enter fits the %s from the hold"), *SpaceItems::Type(Spare.Type).Name) : FString(TEXT("there is a spare in the hold: it can be fitted once landed"));
					if (Ship->IsLanded())
					{
						Row.Act = [this, Index, Stack]()
						{
							const FSpaceStack Taken = Economy.Hold().Take(Stack, 1);
							if (Taken.Count > 0)
							{
								Ship->Machinery().Swap(Index, Taken.Type, Taken.Condition);
							}
						};
					}
					break;
				}
			}
			if (!Row.Act)
			{
				Row.Hint = TEXT("nothing fitted: shipyards sell what goes here");
				Row.Act = []() {};
			}
		}
		Pad();
		BayOfRow.Last() = Index;
	}
	bool bAnyLine = false;
	for (int32 Index = 0; Index < Machinery.Conduits().Num(); ++Index)
	{
		const FSpaceConduit& Line = Machinery.Conduits()[Index];
		if (Line.Health >= 0.95f)
		{
			continue;
		}
		if (!bAnyLine)
		{
			Page.Heading(TEXT("lines needing work"), TEXT(""), TEXT("health"));
			Pad();
			bAnyLine = true;
		}
		FSpaceMenuRow& Row = Page.Add(Line.Name.Left(1).ToUpper() + Line.Name.Mid(1), Line.IsBroken() ? TEXT("parted") : TEXT("leaking"), Percent(Line.Health));
		Row.Glyph = TEXT("line");
		Row.Colour = Line.IsBroken() ? Red : Amber;
		Row.Meter = Line.Health;
		Row.MeterColour = Health(Line.Health);
		Row.Hint = TEXT("mended at its junction box with a multi-tool and a splice, or by a yard");
		Row.Act = []() {};
		Pad();
		LineOfRow.Last() = Index;
	}
	Page.Art = [this, BayOfRow, LineOfRow](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, const int32 Cursor)
	{
		if (Ship)
		{
			DrawPlan(Paint, *Ship, X, Y, W, H, BayOfRow.IsValidIndex(Cursor) ? BayOfRow[Cursor] : -1, LineOfRow.IsValidIndex(Cursor) ? LineOfRow[Cursor] : -1);
		}
	};
}

void ASpaceGameMode::PackPage(FSpaceMenuPage& Page)
{
	Page.Glyph = TEXT("vest");
	Page.Subtitle = FString::Printf(TEXT("What you carry yourself: %s of %s."), *SpaceItems::MassText(PlayerPack.MassKg()), *SpaceItems::MassText(PlayerPack.CapacityKg));
	Page.Heading(TEXT("item"), TEXT("condition"), TEXT("worth"));
	for (int32 Index = 0; Index < PlayerPack.Num(); ++Index)
	{
		const FSpaceStack Stack = PlayerPack.Stacks()[Index];
		const FSpaceItemType& Type = SpaceItems::Type(Stack.Type);
		FSpaceMenuRow& Row = Page.Add(Stack.Count > 1 ? FString::Printf(TEXT("%s  x%d"), *Type.Name, Stack.Count) : Type.Name, Type.Stack > 1 ? FString() : Percent(Stack.Condition),
			Cr(SpaceItems::Worth(Stack) * Stack.Count));
		Row.Glyph = Type.Glyph;
		Row.Detail = ItemCard(Stack);
		if (Type.Stack <= 1)
		{
			Row.Meter = Stack.Condition;
			Row.MeterColour = Health(Stack.Condition);
		}
		if (Type.Kind == ESpaceItemKind::Consumable && Walker)
		{
			Row.Hint = TEXT("Enter uses one");
			const int32 Item = Stack.Type;
			Row.Act = [this, Item]()
			{
				if (Walker && Walker->HealthShare() < 1.0 && PlayerPack.Remove(Item, 1) > 0)
				{
					Walker->Heal(SpaceItems::Type(Item).Power);
				}
			};
		}
		else if (Type.Kind == ESpaceItemKind::Part && Stack.Type == SpaceItems::Find(TEXT("hull_patch")) && Ship)
		{
			Row.Hint = TEXT("Enter claps one on the hull: a tenth of it mended");
			const int32 Item = Stack.Type;
			Row.Act = [this, Item]()
			{
				if (Ship && Ship->HullLevel() < 1.0 && PlayerPack.Remove(Item, 1) > 0)
				{
					Ship->MendHull(0.1);
				}
			};
		}
	}
	if (PlayerPack.IsEmpty())
	{
		Page.Add(TEXT("Nothing.")).Colour = Dim;
	}
	if (Walker && !Walker->IsAboard() && !(Ship && Ship->HasPilot()) && !PlayerPack.IsEmpty())
	{
		FSpaceMenuRow& Drop = Page.Add(TEXT("Put things down here"));
		Drop.Glyph = TEXT("box");
		Drop.Hint = TEXT("Enter lays out a bundle at your feet to leave things in");
		Drop.Act = [this]() { PutDown(); };
	}
	if (Ship && Walker && Walker->IsAboard())
	{
		FSpaceMenuRow& Stow = Page.Add(TEXT("Pass things between your pack and the hold"));
		Stow.Glyph = TEXT("box");
		Stow.Act = [this]() { OpenShipStore(); };
	}
}

void ASpaceGameMode::OpenShipStore()
{
	if (!Ship || !Walker || !Walker->IsAboard()) { return; }
	const auto Build = [this](FSpaceMenuPage& Next)
	{
		TransferPage(Next, &PlayerPack, &Economy.Hold(), TEXT("Pack and hold"),
			TEXT("Aboard, what you carry and what the ship carries can change places."), -1, false);
	};
	if (MenuStack.IsOpen())
	{
		MenuStack.Push(Build);
	}
	else
	{
		MenuOpenedFrame = GFrameCounter;
		MenuStack.Open(Build);
	}
}

void ASpaceGameMode::HoldPage(FSpaceMenuPage& Page)
{
	Page.Glyph = TEXT("box");
	Page.Subtitle = FString::Printf(TEXT("The ship's hold: %d of %d tonnes taken."), Economy.HoldUsed(), Economy.HoldSize());
	Page.Heading(TEXT("stowed"), TEXT("condition"), TEXT("mass"));
	const FSpaceInventory& Hold = Economy.Hold();
	for (int32 Index = 0; Index < Hold.Num(); ++Index)
	{
		const FSpaceStack& Stack = Hold.Stacks()[Index];
		const FSpaceItemType& Type = SpaceItems::Type(Stack.Type);
		FSpaceMenuRow& Row = Page.Add(Stack.Count > 1 ? FString::Printf(TEXT("%s  x%d"), *Type.Name, Stack.Count) : Type.Name, Type.Stack > 1 ? FString() : Percent(Stack.Condition),
			SpaceItems::MassText(Type.MassKg * Stack.Count));
		Row.Glyph = Type.Glyph;
		Row.Detail = ItemCard(Stack);
		Row.Colour = Type.Kind == ESpaceItemKind::Commodity ? Glass : Amber;
	}
	if (Economy.HeldForJobs() > 0)
	{
		FSpaceMenuRow& Row = Page.Add(TEXT("Cargo carried for jobs"), TEXT("not yours to sell"), FString::Printf(TEXT("%d t"), Economy.HeldForJobs()));
		Row.Glyph = TEXT("lock");
		Row.Colour = Amber;
	}
	if (Hold.IsEmpty() && Economy.HeldForJobs() == 0)
	{
		Page.Add(TEXT("Empty.")).Colour = Dim;
	}
}

void ASpaceGameMode::TakenPage(FSpaceMenuPage& Page)
{
	JobsPage(Page, -1);
	WorkRows(Page, ESpaceFaction::None);
	Page.Glyph = TEXT("jobs");
	Page.Subtitle = Economy.Taken().IsEmpty() ? TEXT("No jobs in hand. Ports post work on their boards; the factions give theirs at their own places.") : TEXT("Jobs in hand.");
}

void ASpaceGameMode::AboardPage(FSpaceMenuPage& Page)
{
	Page.Glyph = TEXT("person");
	Page.Subtitle = FString::Printf(TEXT("%d of %d berths taken. Enter on one of the crew opens what they carry: what they are given, they use."), Economy.Crew().Num(), Economy.BerthCount());
	Page.Heading(TEXT("crew"), TEXT("post"), TEXT("a day"));
	for (const FSpaceCrew& Each : Economy.Crew())
	{
		FSpaceMenuRow& Row = Page.Add(Each.Name, FString::Printf(TEXT("%s, %s"), FSpaceEconomy::RoleName(Each.Role), *Grade(Each.Skill).ToLower()), Cr(Each.Wage));
		Row.Glyph = TEXT("person");
		Row.Colour = Amber;
		Row.Hint = FSpaceEconomy::RoleWhat(Each.Role);
		if (const FSpacePerson* Who = Factions.Named(Each.Name))
		{
			const int32 Id = Who->Id;
			Row.Act = [this, Id]() { OpenPack(Id, false); };
		}
	}
	if (Economy.Crew().IsEmpty())
	{
		Page.Add(TEXT("Flying alone. Bars have people looking for a berth.")).Colour = Dim;
	}
}

// --- people -----------------------------------------------------------------------------------

void ASpaceGameMode::TransferPage(FSpaceMenuPage& Page, FSpaceInventory* Yours, FSpaceInventory* Theirs, const FString& Title, const FString& Subtitle, const int32 PersonId, const bool bTrade)
{
	Page.Title = Title;
	Page.Glyph = TEXT("box");
	Page.Subtitle = Subtitle;
	Page.Status = BooksStatus();
	Page.bTwoPane = true;
	if (!Yours || !Theirs)
	{
		return;
	}
	const FSpacePerson* Who = Factions.Person(PersonId);
	// Someone who thinks well of you gives a better price, and the other way about.
	const double Mood = Who ? FMath::Clamp(Factions.Attitude(*Who) / 400.0, -0.15, 0.15) : 0.0;
	Page.PaneTitles[0] = Yours->Title;
	Page.PaneNotes[0] = FString::Printf(TEXT("%s / %s"), *SpaceItems::MassText(Yours->MassKg()), *SpaceItems::MassText(Yours->CapacityKg));
	Page.PaneTitles[1] = Theirs->Title;
	Page.PaneNotes[1] = bTrade ? Cr(Theirs->Credits) : FString::Printf(TEXT("%s / %s"), *SpaceItems::MassText(Theirs->MassKg()), *SpaceItems::MassText(Theirs->CapacityKg));
	for (int32 Side = 0; Side < 2; ++Side)
	{
		FSpaceInventory* From = Side == 0 ? Yours : Theirs;
		FSpaceInventory* To = Side == 0 ? Theirs : Yours;
		for (int32 Index = 0; Index < From->Num(); ++Index)
		{
			const FSpaceStack Stack = From->Stacks()[Index];
			const FSpaceItemType& Type = SpaceItems::Type(Stack.Type);
			// Yours sells for less than it is worth, theirs costs more.
			const int32 Price = bTrade ? FMath::Max(FMath::RoundToInt32(SpaceItems::Worth(Stack) * (Side == 0 ? 0.7 + Mood : 1.25 - Mood)), 1) : 0;
			FSpaceMenuRow& Row = Page.Add(Stack.Count > 1 ? FString::Printf(TEXT("%s  x%d"), *Type.Name, Stack.Count) : Type.Name, FString(), bTrade ? Cr(Price) : Type.Stack > 1 ? FString() : Percent(Stack.Condition));
			Row.Column = Side;
			Row.Glyph = Type.Glyph;
			Row.Detail = ItemCard(Stack);
			if (Type.Stack <= 1)
			{
				Row.Meter = Stack.Condition;
				Row.MeterColour = Health(Stack.Condition);
			}
			const bool bFits = To->Fits(Stack.Type) > 0;
			const bool bCanPay = !bTrade || (Side == 0 ? Theirs->Credits >= Price : Economy.Credits() >= Price);
			Row.Colour = bFits && bCanPay ? Glass : Dim;
			Row.Hint = !bFits ? TEXT("no room for it there") : !bCanPay ? (Side == 0 ? TEXT("they have not the money") : TEXT("more than you have"))
				: bTrade ? (Side == 0 ? TEXT("Enter sells one") : TEXT("Enter buys one")) : (Side == 0 ? TEXT("Enter hands one over") : TEXT("Enter takes one"));
			Row.Act = [this, From, To, Index, Side, Price, bTrade, PersonId, Theirs]()
			{
				if (bTrade && (Side == 0 ? Theirs->Credits < Price : Economy.Credits() < Price))
				{
					return;
				}
				if (FSpaceInventory::Move(*From, *To, Index, 1) > 0)
				{
					if (bTrade)
					{
						if (Side == 0)
						{
							Economy.Pay(Price);
							Theirs->Credits -= Price;
						}
						else
						{
							Economy.Spend(Price);
							Theirs->Credits += Price;
						}
						// A deal done is a little goodwill.
						Factions.Regard(PersonId, 1);
					}
				}
			};
		}
	}
	// A purse that is not being traded with can be emptied.
	if (!bTrade && Theirs->Credits > 0 && Who && !Who->bAlive)
	{
		FSpaceMenuRow& Purse = Page.Add(TEXT("Credits"), FString(), Cr(Theirs->Credits));
		Purse.Column = 1;
		Purse.Glyph = TEXT("credits");
		Purse.Colour = Amber;
		Purse.Hint = TEXT("Enter takes the lot");
		Purse.Act = [this, Theirs]()
		{
			Economy.Pay(Theirs->Credits);
			Theirs->Credits = 0;
		};
	}
	FSpaceMenuRow& Done = Page.Add(TEXT("Done"));
	Done.Column = 0;
	Done.Act = [this]() { MenuStack.Back(); };
}

void ASpaceGameMode::OpenStore(ASpaceStore* Store)
{
	if (!Store)
	{
		return;
	}
	MenuOpenedFrame = MenuStack.IsOpen() ? MenuOpenedFrame : GFrameCounter;
	const TWeakObjectPtr<ASpaceStore> Kept = Store;
	const auto Build = [this, Kept](FSpaceMenuPage& Page)
	{
		ASpaceStore* There = Kept.Get();
		TransferPage(Page, &PlayerPack, There ? &There->Things() : nullptr, There ? There->Things().Title : FString(TEXT("Gone")),
			There && There->IsBundle() ? TEXT("What is left here stays here, as long as nobody else finds it.") : TEXT("Take what you want of it, or leave things in it."), -1, false);
	};
	if (MenuStack.IsOpen())
	{
		MenuStack.Push(Build);
	}
	else
	{
		MenuStack.Open(Build);
	}
}

void ASpaceGameMode::PutDown()
{
	if (!Walker || !Planet)
	{
		return;
	}
	// On the ground a pace ahead (aboard a ship things go in her hold instead).
	const FVector Up = Walker->GetActorLocation().GetSafeNormal();
	FVector Ahead = Walker->GetActorForwardVector();
	Ahead = (Ahead - Up * FVector::DotProduct(Ahead, Up)).GetSafeNormal();
	FVector At = Walker->GetActorLocation() + Ahead * 90.0;
	FHitResult Floor;
	FCollisionQueryParams Query(FName(TEXT("PutDown")), false, Walker);
	if (GetWorld()->LineTraceSingleByChannel(Floor, At + Up * 60.0, At - Up * 300.0, ECC_Visibility, Query))
	{
		At = Floor.ImpactPoint;
	}
	else
	{
		At -= Up * 91.0;
	}
	ASpaceStore* Bundle = GetWorld()->SpawnActor<ASpaceStore>(At, FRotationMatrix::MakeFromZX(Up, Ahead).Rotator());
	if (Bundle)
	{
		Bundle->Fit(true, TEXT("Things put down"), FLinearColor::Black);
		OpenStore(Bundle);
	}
}

void ASpaceGameMode::OpenPack(const int32 PersonId, const bool bTrade)
{
	FSpacePerson* Who = Factions.Person(PersonId);
	if (!Who)
	{
		return;
	}
	MenuOpenedFrame = MenuStack.IsOpen() ? MenuOpenedFrame : GFrameCounter;
	const FString Subtitle = !Who->bAlive ? FString(TEXT("What they had on them.")) : bTrade ? FString::Printf(TEXT("%s will buy and sell from their own pack. What they think of you moves the price."), *Who->Name)
		: FString::Printf(TEXT("%s uses what they carry: a better weapon, armour, a better tool."), *Who->Name);
	const FString Title = !Who->bAlive ? FString::Printf(TEXT("%s (dead)"), *Who->Name) : Who->Name;
	FSpaceInventory* Theirs = &Who->Pack;
	const auto Build = [this, Theirs, Title, Subtitle, PersonId, bTrade](FSpaceMenuPage& Page) { TransferPage(Page, &PlayerPack, Theirs, Title, Subtitle, PersonId, bTrade); };
	if (MenuStack.IsOpen())
	{
		MenuStack.Push(Build);
	}
	else
	{
		MenuStack.Open(Build);
	}
}

void ASpaceGameMode::OpenTalk(const int32 PersonId)
{
	if (!Factions.Person(PersonId))
	{
		return;
	}
	MenuOpenedFrame = GFrameCounter;
	MenuStack.Open([this, PersonId](FSpaceMenuPage& Page) { TalkPage(Page, PersonId); });
}

void ASpaceGameMode::TalkPage(FSpaceMenuPage& Page, const int32 PersonId)
{
	const FSpacePerson* Who = Factions.Person(PersonId);
	if (!Who)
	{
		return;
	}
	const FSpaceFactionInfo& Info = FSpaceFactions::Info(Who->Faction);
	const ESpaceStanding Feels = Factions.AttitudeTier(*Who);
	Page.Title = Who->Name;
	Page.Glyph = TEXT("person");
	Page.Accent = Info.Colour;
	Page.Subtitle = FString::Printf(TEXT("%s%s%s  ·  %s  ·  thinks of you: %s"), *Factions.RankName(*Who), Who->Faction < ESpaceFaction::Count ? TEXT(" of the ") : TEXT(""),
		Who->Faction < ESpaceFaction::Count ? Info.Name : TEXT(""), TemperName(Who->Temper), FSpaceFactions::StandingName(Feels));
	Page.Status = BooksStatus();
	const bool bWilling = Feels >= ESpaceStanding::Wary;
	const int32 Place = Who->Place;
	// Their own business, if they keep one of the port's services.
	const FString Role = Who->Role;
	if (Place >= 0 && Economy.MarketAt(Place) && (Role == TEXT("trader") || Role == TEXT("farmer") || Role == TEXT("dock_master") || Role == TEXT("mechanic") || Role == TEXT("bartender")))
	{
		FSpaceMenuRow& Work = Page.Add(Role == TEXT("dock_master") ? TEXT("See the job board") : Role == TEXT("mechanic") ? TEXT("Talk about the ship") : Role == TEXT("bartender") ? TEXT("Ask who is looking for a berth")
			: TEXT("See the market"));
		Work.Glyph = Role == TEXT("dock_master") ? TEXT("jobs") : Role == TEXT("mechanic") ? TEXT("yard") : Role == TEXT("bartender") ? TEXT("person") : TEXT("market");
		Work.Act = [this, Place, Role]()
		{
			MenuStack.Close();
			OpenServices(Place, Role);
		};
	}
	// The port's own business with whoever has prisoners in their brig.
	if (Role == TEXT("dock_master") && Place >= 0)
	{
		PrisonerRows(Page, Place);
	}
	// One of the crew: what they are told, they do.
	ASpaceNpc* Mate = Who->bKeep ? CrewAboard.FindRef(Who->Name).Get() : nullptr;
	if (IsValid(Mate) && !Mate->IsDead())
	{
		Page.Subtitle = FString::Printf(TEXT("One of your crew  ·  %s"), *Mate->Doing());
		const bool bCanCome = Ship && Ship->Class().bWalkIn && Ship->IsLanded();
		const auto Order = [this, &Page, Mate](const TCHAR* Words, const TCHAR* Hint, const ASpaceNpc::EOrder What, const bool bCan)
		{
			FSpaceMenuRow& Row = Page.Add(Words);
			Row.Glyph = TEXT("person");
			Row.Colour = Mate->Order() == What ? Amber : bCan ? Glass : Dim;
			Row.Hint = Mate->Order() == What ? FString(TEXT("this is what they are doing")) : FString(Hint);
			if (bCan && Mate->Order() != What)
			{
				const TWeakObjectPtr<ASpaceNpc> Kept = Mate;
				Row.Act = [this, Kept, What]()
				{
					if (!Kept.IsValid())
					{
						return;
					}
					// (Each who comes along has a place of their own behind the captain.)
					int32 Along = 0;
					for (const TPair<FString, TObjectPtr<ASpaceNpc>>& Each : CrewAboard)
					{
						Along += IsValid(Each.Value) && Each.Value != Kept.Get() && Each.Value->Order() == ASpaceNpc::EOrder::Follow ? 1 : 0;
					}
					Kept->SetFollowSlot(Along);
					Kept->SetOrder(What);
					MenuStack.Close();
				};
			}
		};
		Order(TEXT("Come with me"), bCanCome ? TEXT("they follow you on foot, and fight what you fight") : TEXT("only from a ship stood on the ground that can be walked off"), ASpaceNpc::EOrder::Follow, bCanCome);
		Order(TEXT("Hold here"), TEXT("they stay where they stand until told otherwise"), ASpaceNpc::EOrder::Hold, Mate->IsOutWithPlayer());
		Order(TEXT("Back to your post"), TEXT("aboard, to their station"), ASpaceNpc::EOrder::Post, true);
		FSpaceMenuRow& Kit = Page.Add(TEXT("See what they carry"));
		Kit.Glyph = TEXT("box");
		Kit.Hint = TEXT("what they are given, they use: a better weapon, armour, a better tool, charge packs");
		Kit.Act = [this, PersonId]() { OpenPack(PersonId, false); };
		Page.Add(TEXT("Carry on")).Act = [this]() { MenuStack.Back(); };
		return;
	}
	// Something carried for them.
	if (const FSpaceCommission* Waiting = Factions.DispatchFor(PersonId))
	{
		const bool bHave = PlayerPack.Count(Waiting->Item) > 0;
		FSpaceMenuRow& Hand = Page.Add(TEXT("Put the sealed dispatch in their hand"), FString(), TEXT("+") + Cr(Waiting->Pay));
		Hand.Glyph = TEXT("lock");
		Hand.Colour = bHave ? Amber : Dim;
		Hand.Hint = bHave ? FString::Printf(TEXT("\"%s\", for the %s"), *Waiting->Title, FSpaceFactions::Info(Waiting->For).Short) : FString(TEXT("you do not have it on you"));
		if (bHave)
		{
			Hand.Act = [this, PersonId]() { Factions.HandOver(PersonId, PlayerPack); };
		}
	}
	// The head of a place is who gives out its faction's work.
	if (Who->bLeader && Who->Faction < ESpaceFaction::Count && bWilling)
	{
		const ESpaceFaction Theirs = Who->Faction;
		FSpaceMenuRow& Ask = Page.Add(TEXT("Ask what needs doing"));
		Ask.Glyph = TEXT("jobs");
		Ask.Hint = FString::Printf(TEXT("work for the %s: paid in credits and in their regard"), Info.Name);
		Ask.Act = [this, Theirs, Place]() { MenuStack.Push([this, Theirs, Place](FSpaceMenuPage& Next) { FactionPage(Next, Theirs, Place); Next.Status = BooksStatus(); }); };
	}
	FSpaceMenuRow& Trade = Page.Add(TEXT("Trade from what they carry"), FString(), FString::Printf(TEXT("%d kinds of thing, %s"), Who->Pack.Num(), *Cr(Who->Pack.Credits)));
	Trade.Glyph = TEXT("box");
	Trade.Colour = bWilling ? Glass : Dim;
	Trade.Hint = bWilling ? TEXT("their own things, for money, at their price") : TEXT("they want nothing to do with you");
	if (bWilling)
	{
		Trade.Act = [this, PersonId]() { OpenPack(PersonId, true); };
	}
	if (bWilling)
	{
		FSpaceMenuRow& Told = Page.Add(TEXT("Ask for the news"), FString(), Factions.Heard().Num() > 0 ? FString::Printf(TEXT("%d things"), Factions.Heard().Num()) : FString());
		Told.Hint = TEXT("What has been happening in the system, as it is told here.");
		Told.Act = [this, PersonId]() { MenuStack.Push([this, PersonId](FSpaceMenuPage& Next) { NewsPage(Next, PersonId); }); };
	}
	// How things are at their place, from the world: what is short, who holds it, the mood, sieges, feasts, raiders.
	if (bWilling && Place >= 0 && Sim.IsBuilt() && Sim.Settlement(Place))
	{
		const bool bTrusted = Feels >= ESpaceStanding::Liked;
		FSpaceMenuRow& Here = Page.Add(TEXT("Ask how things are here"));
		Here.Glyph = TEXT("market");
		Here.Hint = FString::Printf(TEXT("what is going on at %s, as they see it"), *Sim.PlaceName(Place));
		Here.Act = [this, PersonId, Place, bTrusted]()
		{
			MenuStack.Push([this, PersonId, Place, bTrusted](FSpaceMenuPage& Next)
			{
				const FSpacePerson* Speaker = Factions.Person(PersonId);
				Next.Title = FString::Printf(TEXT("How things are at %s"), *Sim.PlaceName(Place));
				Next.Glyph = TEXT("market");
				Next.Subtitle = Speaker ? FString::Printf(TEXT("as %s tells it"), *Speaker->Name) : FString();
				Next.Status = BooksStatus();
				for (const TPair<FString, FString>& Line : Sim.TalkOf(Place, Factions, bTrusted))
				{
					FSpaceMenuRow& Row = Next.Add(Line.Key);
					Row.Glyph = Line.Value;
					Row.Act = []() {};
				}
				Next.Add(TEXT("Thank them")).Act = [this]() { MenuStack.Back(); };
			});
		};
	}
	// The hours they keep, if they are here to be asked.
	for (TActorIterator<ASpaceNpc> Each(GetWorld()); Each && bWilling; ++Each)
	{
		if (Each->Person() == PersonId)
		{
			FSpaceMenuRow& Hours = Page.Add(TEXT("Ask how their day goes"));
			Hours.Hint = Each->Day();
			Hours.Act = []() {};
			break;
		}
	}
	FSpaceMenuRow& Chain = Page.Add(TEXT("Ask who they answer to"));
	Chain.Glyph = Info.Emblem;
	const TArray<const FSpacePerson*> Above = Factions.Superiors(PersonId);
	FString Line;
	for (const FSpacePerson* Each : Above)
	{
		Line += (Line.IsEmpty() ? TEXT("") : TEXT(", who answers to ")) + FString::Printf(TEXT("%s (%s)"), *Each->Name, *Factions.RankName(*Each));
	}
	Chain.Hint = Above.IsEmpty() ? (Who->bLeader ? FString(TEXT("\"Here? Nobody. It stops with me.\"")) : FString(TEXT("\"Nobody round here.\""))) : FString::Printf(TEXT("\"%s.\""), *Line);
	Chain.Act = []() {};
	if (Who->Faction < ESpaceFaction::Count)
	{
		const ESpaceFaction Theirs = Who->Faction;
		FSpaceMenuRow& About = Page.Add(FString::Printf(TEXT("Ask about the %s"), Info.Name));
		About.Glyph = Info.Emblem;
		About.Hint = Info.What;
		About.Act = [this, Theirs, Place]() { MenuStack.Push([this, Theirs, Place](FSpaceMenuPage& Next) { FactionPage(Next, Theirs, Place); Next.Status = BooksStatus(); }); };
		// The head of a place can take an oath.
		if (Who->bLeader && Factions.Member() != Theirs)
		{
			const FString Why = Factions.CannotJoin(Theirs);
			FSpaceMenuRow& Oath = Page.Add(FString::Printf(TEXT("Ask to join the %s"), Info.Name), FString(), FString::Printf(TEXT("as %s"), Info.Titles[0]));
			Oath.Glyph = Info.Emblem;
			Oath.Colour = Why.IsEmpty() ? Amber : Dim;
			Oath.Hint = Why.IsEmpty() ? FString(TEXT("\"Then say the words, and we will see what you are made of.\"")) : FString::Printf(TEXT("\"Not yet.\"  (%s)"), *Why);
			if (Why.IsEmpty())
			{
				Oath.Act = [this, Theirs]() { Factions.Join(Theirs); };
			}
		}
	}
	Page.Add(TEXT("Leave them to it")).Act = [this]() { MenuStack.Back(); };
	// Their card, beside.
	const int32 Attitude = Factions.Attitude(*Who);
	const FString Name = Who->Name;
	const FString RankName = Factions.RankName(*Who);
	const ESpaceFaction Theirs = Who->Faction;
	Page.Art = [this, Attitude, Name, RankName, Theirs, Feels](const FSpacePaint& Paint, const float X, const float Y, const float W, const float H, int32)
	{
		const FSpaceFactionInfo& Of = FSpaceFactions::Info(Theirs);
		Glyph(Paint, TEXT("person"), X + W * 0.5f - 70.f, Y + 10.f, 140.f, Of.Colour, 4.f);
		Paint.Text(Name, X + W * 0.5f, Y + 166.f, 30.f, Ink, FSpacePaint::Centre, FSpacePaint::Medium);
		Paint.Text(RankName, X + W * 0.5f, Y + 206.f, 21.f, Of.Colour, FSpacePaint::Centre);
		if (Theirs < ESpaceFaction::Count)
		{
			Glyph(Paint, Of.Emblem, X + W * 0.5f - 18.f, Y + 244.f, 36.f, Of.Colour);
			Paint.Text(Of.Name, X + W * 0.5f, Y + 288.f, 19.f, InkDim, FSpacePaint::Centre);
		}
		const float BarY = Y + 360.f;
		Label(Paint, TEXT("thinks of you"), X + 20.f, BarY - 26.f, 14.f, InkDim);
		Paint.Text(FString::Printf(TEXT("%s  %+d"), FSpaceFactions::StandingName(Feels), Attitude), X + W - 20.f, BarY - 32.f, 22.f, Health((Attitude + 100) / 200.0), FSpacePaint::Right, FSpacePaint::Medium);
		StandingBar(Paint, X + 20.f, BarY, W - 40.f, Attitude);
	};
}
