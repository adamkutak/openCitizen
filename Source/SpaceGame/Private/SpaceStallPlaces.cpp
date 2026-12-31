#include "SpaceStallPlaces.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceSite.h"

namespace SpaceStallPlaces
{
	enum class EDoes : uint8 { Look, Pick, Sell, Work };
	struct FSpot { double X, Y, Turn; EDoes Does; }; // turn 0: into the shop; 180: out to the street
	struct FFront { const TCHAR* Part; TArray<FSpot> Spots; };

	// (Proved on the collision of everything round them in the city's plan. Whoever sells where there is no room behind the board stands at its side.)
	static const TArray<FFront>& Fronts()
	{
		static const TArray<FFront> Known = {
		{TEXT("tn50_luthier"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_courier"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_kelp"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_pulse"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_armature"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_relic"), {{.62, -.62, 0., EDoes::Look}, {1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_apothecary"), {{.55, -.40, 0., EDoes::Pick}, {1.4, -.40, 0., EDoes::Pick}, {-.69, 2.5, 180., EDoes::Sell}}},
		{TEXT("nl41_dye"), {{1.0, -.65, 0., EDoes::Look}, {.7, 1.5, 0., EDoes::Sell}}},
		{TEXT("tn50_orrery"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_pressure"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_brocade"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_steam"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_relay"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_camera"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_chart"), {{-.62, -.62, 0., EDoes::Look}, {-1.42, -.62, 0., EDoes::Look}, {.73, 2.55, 180., EDoes::Sell}}},
		{TEXT("nl41_splice"), {{-.8, -.62, 0., EDoes::Look}, {-.5, 1.5, 0., EDoes::Sell}}},
		{TEXT("tn50_oven"), {{-.1, -.40, 0., EDoes::Pick}, {.9, -.40, 0., EDoes::Pick}, {1.95, -.40, 0., EDoes::Pick}, {-1.73, 3.55, 180., EDoes::Sell}}},
		{TEXT("tn50_chandler"), {{-3.0, -.40, 0., EDoes::Pick}, {-2.1, -.40, 0., EDoes::Pick}, {-1.1, -.40, 0., EDoes::Pick}, {.2, -.40, 0., EDoes::Pick}}},
		{TEXT("tn50_dive"), {{.0, -.62, 0., EDoes::Look}, {1.3, -.62, 0., EDoes::Look}, {2.7, -.62, 0., EDoes::Look}}},
		{TEXT("tn50_cast"), {{-2.1, -.40, 0., EDoes::Pick}, {-1.1, -.40, 0., EDoes::Pick}, {-.1, -.40, 0., EDoes::Pick}, {1.686, 3.5, 180., EDoes::Sell}}},
		{TEXT("nl41_broth"), {{1.2, -.7, 0., EDoes::Look}, {1.0, 2.15, 180., EDoes::Sell}}},
		{TEXT("nl41_optic"), {{-2.0, -.62, 0., EDoes::Look}, {-1.0, -.62, 0., EDoes::Look}, {.0, -.62, 0., EDoes::Look}, {-1.0, 2.45, 0., EDoes::Sell}}},
		{TEXT("nl41_garden"), {{1.1, -.40, 0., EDoes::Pick}, {2.1, -.40, 0., EDoes::Pick}, {-2.1, -.6, 0., EDoes::Look}, {1.8, 2.5, 0., EDoes::Sell}}},
		{TEXT("nl41_overhaul"), {{.8, -.7, 0., EDoes::Look}, {-1.2, 2.2, -90., EDoes::Work}, {2.2, 3.4, 0., EDoes::Sell}}},
		{TEXT("nl41_dispatch"), {{2.4, -.62, 0., EDoes::Look}}},
		{TEXT("nl41_tap"), {{-1.0, -.5, 0., EDoes::Look}, {.0, -.5, 0., EDoes::Look}, {1.4, -.6, 160., EDoes::Sell}}},
		{TEXT("nl41_ice"), {{-1.9, -.40, 0., EDoes::Pick}, {-.7, -.40, 0., EDoes::Pick}, {.6, -.40, 0., EDoes::Pick}, {2.1, -.6, 160., EDoes::Sell}}},
		{TEXT("tn50_bloom"), {{-2.0, -.40, 0., EDoes::Pick}, {-.7, -.40, 0., EDoes::Pick}, {.6, -.40, 0., EDoes::Pick}, {2.1, -.6, 160., EDoes::Sell}}},
		{TEXT("nl41_iris"), {{.9, -.5, 0., EDoes::Look}}},
		{TEXT("tn50_locker"), {{-.3, -.55, 0., EDoes::Look}}},
		{TEXT("nl41_drop"), {{-.3, -.55, 0., EDoes::Look}}},
		{TEXT("nl41_lung"), {{.9, -.55, 0., EDoes::Work}}},
		{TEXT("nl41_valve"), {{-.7, -.55, 0., EDoes::Work}, {.8, -.55, 0., EDoes::Work}}},
		{TEXT("nl41_hatch"), {{.0, -.55, 0., EDoes::Work}}},
		{TEXT("ub49_extractor"), {{.0, -.95, 0., EDoes::Work}}},
		{TEXT("ub49_interchanger"), {{.0, -.95, 0., EDoes::Work}}},
		{TEXT("ub49_lathecart"), {{.0, -1.62, 0., EDoes::Work}}},
		{TEXT("ub49_mender"), {{-.35, -1.6, 0., EDoes::Pick}, {.4, -1.6, 0., EDoes::Pick}, {-1.15, -.9, 155., EDoes::Sell}}},
		{TEXT("ub49_porcelain"), {{-.35, -1.6, 0., EDoes::Pick}, {.37, -1.6, 0., EDoes::Pick}, {1.05, -.9, -155., EDoes::Sell}}},
		{TEXT("ub49_salvage"), {{-.4, -1.6, 0., EDoes::Pick}, {.4, -1.6, 0., EDoes::Pick}, {-1.25, -.9, 155., EDoes::Sell}}},
		{TEXT("ub49_streetgoods_service"), {{.0, -.5, 0., EDoes::Work}}},
		{TEXT("ub49_verge_service"), {{.3, -.5, 0., EDoes::Work}}},
		{TEXT("ub49_verge_herbs"), {{.0, -.5, 0., EDoes::Look}}},
		{TEXT("ub49_square_produce"), {{-1.1, -1.5, 0., EDoes::Pick}, {1.1, -1.5, 0., EDoes::Pick}, {2.2, -.5, 120., EDoes::Sell}}},
		{TEXT("ub49_square_tea"), {{-1.1, -1.5, 0., EDoes::Pick}, {1.1, -1.5, 0., EDoes::Pick}, {2.2, -.5, 120., EDoes::Sell}}},
		};
		return Known;
	}

	static constexpr double CellM = 24.;
	static FIntPoint Cell(const FVector& At) { return FIntPoint(FMath::FloorToInt32(At.X/CellM), FMath::FloorToInt32(At.Y/CellM)); }
}

bool FSpaceStallPlaces::On()
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorStallPlaces"));
	return bOn;
}

void FSpaceStallPlaces::Take(const ASpaceSite& Site, const FSpaceQuarterActivity& Plan)
{
	using namespace SpaceStallPlaces;
	using EUse = FSpaceQuarterActivity::EUse;
	All = Plan.Places(); First = All.Num(); Cells.Reset();
	int32 Models = 0, Count[4] = {};
	TArray<FVector> Lutes;
	if (On())
	{
		TMap<FString, const FFront*> Of;
		for (const FFront& Each : Fronts()) { Of.Add(FString(TEXT("SM_"))+Each.Part, &Each); }
		const FTransform Ground = Site.GetActorTransform();
		const auto Metres = [&](const FVector& World) { return ASpaceSite::SiteMetersFromLocalCm(Ground.InverseTransformPositionNoScale(World), Site.IsModularV2()); };
		TInlineComponentArray<UInstancedStaticMeshComponent*> Shapes(&Site);
		for (const UInstancedStaticMeshComponent* Many : Shapes)
		{
			const UStaticMesh* Mesh = Many ? Many->GetStaticMesh() : nullptr;
			const FFront* const* Front = Mesh ? Of.Find(Mesh->GetName()) : nullptr;
			if (!Front) { continue; }
			for (int32 I = 0; I < Many->GetInstanceCount(); ++I)
			{
				FTransform At;
				if (!Many->GetInstanceTransform(I, At, true)) { continue; }
				++Models;
				if (Lutes.Num() < 12 && Mesh->GetName() == TEXT("SM_tn50_luthier")) { Lutes.Add(Metres(At.TransformPosition(FVector(-69., -133., 0.)))); }
				const FString Id = FString::Printf(TEXT("%s/%d"), (*Front)->Part, I);
				for (const FSpot& Spot : (*Front)->Spots)
				{
					// (The models came in with their depth the other way round.)
					const double Way = FMath::DegreesToRadians(Spot.Turn);
					const FVector Stands = At.TransformPosition(FVector(Spot.X, -Spot.Y, 0.)*100.), Ahead = At.TransformPosition(FVector(Spot.X-FMath::Sin(Way), -Spot.Y-FMath::Cos(Way), 0.)*100.);
					FSpaceQuarterActivity::FSlot Slot;
					Slot.Use = Spot.Does == EDoes::Sell ? EUse::Staff : EUse::Stand;
					Slot.Point = Slot.Approach = Metres(Stands);
					Slot.Facing = Metres(Ahead)-Slot.Point; Slot.Facing.Z = 0.;
					if (!Slot.Facing.Normalize()) { continue; }
					// (Each a place of its own: who sells there does not depend on who looks, and a machine is no shop.)
					FPlace& Place = All.AddDefaulted_GetRef();
					Place.Id = Id; Place.Trade = (*Front)->Part;
					Place.Kind = Spot.Does == EDoes::Work ? TEXT("repair") : Spot.Does == EDoes::Sell ? TEXT("stall") : TEXT("browsing");
					Place.Day = Spot.Does == EDoes::Work ? .55 : .7; Place.Night = Spot.Does == EDoes::Work ? .15 : .3;
					Place.Slots.Add(Slot);
					++Count[static_cast<int32>(Spot.Does)];
				}
			}
		}
	}
	for (int32 P = 0; P < All.Num(); ++P) { for (const auto& Slot : All[P].Slots) { Cells.FindOrAdd(Cell(Slot.Point)).AddUnique(P); } }
	// (Which way round the models lie, told by the plan itself: its customer in a luthier's stands 69 cm left of the middle and 1.33 m in.)
	int32 Right = 0;
	for (const FVector& At : Lutes) { Right += Plan.Places().ContainsByPredicate([&](const FPlace& Each) { return Each.Slots.ContainsByPredicate([&](const auto& Slot) { return Slot.Use == EUse::Customer && FVector::DistSquared(Slot.Point, At) < .09; }); }); }
	UE_LOG(LogTemp, Display, TEXT("[stalls] the right way round: %d of %d"), Right, Lutes.Num());
	UE_LOG(LogTemp, Display, TEXT("[stalls] %d shops, carts and machines: %d places to look, %d to pick something up, %d to sell, %d to work, beside the plan's own %d"), Models, Count[0], Count[1], Count[2], Count[3], First);
}

void FSpaceStallPlaces::Nearby(const FVector& AtM, const double RadiusM, TArray<int32>& Out) const
{
	using namespace SpaceStallPlaces;
	Out.Reset();
	if (AtM.ContainsNaN() || !(RadiusM >= 0.) || RadiusM > 500.) { return; }
	TArray<TPair<double, int32>> Found;
	const FIntPoint Low = Cell(AtM-FVector(RadiusM)), High = Cell(AtM+FVector(RadiusM));
	for (int32 X = Low.X; X <= High.X; ++X) for (int32 Y = Low.Y; Y <= High.Y; ++Y)
	{
		if (const TArray<int32>* Here = Cells.Find(FIntPoint(X, Y)))
		{
			for (const int32 P : *Here)
			{
				double Off = 1.e12;
				for (const auto& Slot : All[P].Slots) { Off = FMath::Min(Off, FVector::DistSquared(Slot.Point, AtM)); }
				if (Off <= RadiusM*RadiusM) { Found.Emplace(Off, P); }
			}
		}
	}
	Found.Sort([](const auto& A, const auto& B) { return A.Key < B.Key || (A.Key == B.Key && A.Value < B.Value); });
	for (const auto& Each : Found) { if (Out.IsEmpty() || Out.Last() != Each.Value) { Out.Add(Each.Value); } }
}
