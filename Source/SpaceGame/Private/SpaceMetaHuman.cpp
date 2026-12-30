#include "SpaceMetaHuman.h"
#include "Algo/AnyOf.h"
#include "SpaceHeadwear.h"
#include "SpaceDailyLife.h"
#include "SpacePortraitResponse.h"
#include "SpaceCounterItems.h"
#include "SpaceLocalCasting.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Rendering/SkeletalMeshRenderData.h"

#include "Animation/AnimInstance.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/BulkData.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SpaceAnimInstance.h"
#include "SpaceFaceAnimInstance.h"
#include "SpaceSmartObjectRegistry.h"
#include "SpaceSite.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpaceMetaHuman, Log, All);

namespace
{
	TAutoConsoleVariable<int32> CVarNpcSingleArchetype(
		TEXT("space.NpcSingleArchetype"),
		0,
		TEXT("Use the single 1.799 m calibration mannequin for seat and clothing tests. By default each resident has an individual appearance."),
		ECVF_Default);

	const FName HeadPartTag(TEXT("SpaceMetaHumanHead"));
	const FName FacePartTag(TEXT("SpaceMetaHumanFace"));
	const FName ClothedSkinBodyTag(TEXT("SpaceClothedSkinBody"));
	const FName CustomUniformTag(TEXT("SpaceCustomUniform"));
	const FName CivilianHandsSlot(TEXT("CivilianHands"));
	const FName BackUnitSlot(TEXT("OrbitalPack"));
	const FName CrowdTopTag(TEXT("SpaceCrowdTop"));
	const FName CrowdBottomTag(TEXT("SpaceCrowdBottom"));
	const FName CrowdShoesTag(TEXT("SpaceCrowdShoes"));
	const TCHAR* MetaHumanRoot = TEXT("/Game/MetaHumans");
	const TCHAR* BodyAnimBpPackage = TEXT("/Game/Animation/Blueprints/ABP_SpaceMetaHuman_Body");
	const TCHAR* FaceAnimBpPackage = TEXT("/Game/Animation/Blueprints/ABP_SpaceMetaHuman_Face");

	// Resolve from the actual skeletal mesh in both the cast registry and
	// the costume assembler. The two heads of each crowd build share a cut.
	FString OrbitalCut(const FString& BodyName, const bool bCrowd)
	{
		FString Cut = BodyName.ToLower();
		if (!Cut.RemoveFromStart(TEXT("skm_mhc_")) || !Cut.RemoveFromEnd(TEXT("_bodymesh")))
		{
			return FString();
		}
		if (bCrowd)
		{
			Cut.RemoveFromEnd(TEXT("_head01"));
			Cut.RemoveFromEnd(TEXT("_head02"));
		}
		return Cut;
	}

	FString OrbitalPackage(const FString& Cut)
	{
		return TEXT("/Game/MetaHumans/CustomOutfits/Orbital/SKM_Orbital_") + Cut;
	}

	bool IsFleetOfficer(const FString& Role)
	{
		return Role.Contains(TEXT("officer")) || Role.Contains(TEXT("commander")) || Role.Contains(TEXT("admiral"));
	}

	bool IsPacketCrew(const FString& Role)
	{
		return Role.Contains(TEXT("smuggler")) || Role.Contains(TEXT("outlaw")) || Role.Contains(TEXT("captain"));
	}

	// Lived-in clothes: waistcoats, tunics, long coats, rolled sleeves (frontier_tailoring.py). Most people
	// in the ports, the outposts and on the working decks wear them. Pilots, guards and officers keep theirs.
	FString FrontierCut(const FString& Cut, const FString& Role, const FString& Region, const int32 Seed)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFrontier"));
		if (bPrior) { return FString(); }
		// Shares in percent: rigger, drifter, broker, hand. They add up to a hundred: the older coats
		// (street, transit, shop, quay, folio, exchange, host, packet) have closed backs now and may bend, but look less of this place.
		// The last three are taken off the top: tunic, overall, tabard. Whoever draws none of them wears what they always wore.
		struct FShare { const TCHAR* Roles; int32 Rigger, Drifter, Broker, Hand, Tunic, Fitter, Tabard; };
		static const FShare Shares[] = {
			{TEXT(" engineer mechanic tech refinery_tech deck_crew "), 62, 0, 0, 38, 0, 40, 0},
			{TEXT(" worker scrapper miner loadmaster cargo hauler dockhand cargo_loader "), 42, 16, 4, 38, 6, 30, 12},
			{TEXT(" traveller patron "), 22, 34, 32, 12, 18, 4, 22},
			{TEXT(" colonist settler farmer "), 24, 42, 8, 26, 26, 10, 16},
			{TEXT(" citizen meridian_citizen_a meridian_citizen_b resident civilian "), 18, 26, 38, 18, 26, 3, 12},
			{TEXT(" trader merchant shopkeeper leader "), 14, 26, 34, 26, 24, 0, 20},
			{TEXT(" bartender barkeep barista cook server "), 25, 0, 0, 75, 30, 0, 0},
			{TEXT(" dock_master "), 60, 0, 40, 0, 0, 20, 0},
			{TEXT(" scientist senate_aide "), 0, 10, 75, 15, 20, 0, 0},
			{TEXT(" smuggler outlaw captain "), 34, 36, 30, 0, 0, 0, 22},
		};
		// Four in five townspeople had a hem at the middle of the thigh (drifter, broker, tunic, tabard). Here fewer than half have. -MixedCuts, off until compared.
		static const FShare Mixed[] = {
			{TEXT(" worker scrapper miner loadmaster cargo hauler dockhand cargo_loader "), 46, 8, 6, 40, 4, 30, 8},
			{TEXT(" traveller patron "), 30, 20, 28, 22, 8, 16, 12},
			{TEXT(" colonist settler farmer "), 30, 26, 10, 34, 12, 18, 10},
			{TEXT(" citizen meridian_citizen_a meridian_citizen_b resident civilian "), 26, 14, 30, 30, 10, 14, 6},
			{TEXT(" trader merchant shopkeeper leader "), 24, 16, 32, 28, 14, 6, 12},
		};
		static const bool bMixed = FParse::Param(FCommandLine::Get(), TEXT("MixedCuts"));
		const FString Word = TEXT(" ") + Role.ToLower() + TEXT(" ");
		const FShare* Mix = nullptr;
		for (const FShare& Share : Mixed)
		{
			if (bMixed && FString(Share.Roles).Contains(Word)) { Mix = &Share; break; }
		}
		for (const FShare& Share : Shares)
		{
			if (!Mix && FString(Share.Roles).Contains(Word)) { Mix = &Share; break; }
		}
		static const FShare Deck = {TEXT(""), 46, 14, 0, 40, 0, 34, 0};
		if (Region == TEXT("ship"))
		{
			if (Role == TEXT("pilot") || Role == TEXT("guard") || Role == TEXT("gunner") || Role == TEXT("marine")
				|| IsFleetOfficer(Role)) { return FString(); }
			Mix = &Deck;
		}
		if (!Mix) { return FString(); }
		static const bool bFourCuts = FParse::Param(FCommandLine::Get(), TEXT("PriorFourCuts"));
		if (!bFourCuts)
		{
			uint32 Draw = (static_cast<uint32>(Seed)+0x51ed27u)^GetTypeHash(Cut)*131u;
			Draw = (Draw^(Draw>>16))*0x45d9f3bu;
			int32 Turn = static_cast<int32>((Draw^(Draw>>16))%100u);
			for (const auto& Line : {TPair<const TCHAR*, int32>(TEXT("tunic_"), Mix->Tunic), TPair<const TCHAR*, int32>(TEXT("fitter_"), Mix->Fitter), TPair<const TCHAR*, int32>(TEXT("tabard_"), Mix->Tabard)})
			{
				if (Turn >= 0 && Turn < Line.Value && FPackageName::DoesPackageExist(OrbitalPackage(Line.Key+Cut))) { return Line.Key+Cut; }
				Turn -= Line.Value;
			}
		}
		uint32 Pick = (static_cast<uint32>(Seed)^GetTypeHash(Cut)*31u)*2654435761u;
		Pick = (Pick^(Pick>>15))*2246822519u;
		int32 Roll = static_cast<int32>((Pick^(Pick>>13))%100u);
		// On the sand people wrap up.
		if (Region == TEXT("mos_karran") && Roll < 40 && Mix->Drifter > 0) { Roll = Mix->Rigger; }
		const TPair<const TCHAR*, int32> Lines[] = {{TEXT("rigger_"), Mix->Rigger}, {TEXT("drifter_"), Mix->Drifter},
			{TEXT("broker_"), Mix->Broker}, {TEXT("hand_"), Mix->Hand}};
		for (const auto& Line : Lines)
		{
			if (Roll < Line.Value)
			{
				const FString Dress = Line.Key + Cut;
				return FPackageName::DoesPackageExist(OrbitalPackage(Dress)) ? Dress : FString();
			}
			Roll -= Line.Value;
		}
		return FString();
	}

	// Costumes must agree between background streaming and assembly. Fall
	// back to the resident's ordinary clothes on builds with a partial cast.
	FString DutyCut(const FString& BodyName, const bool bCrowd, const FString& Role, const FString& Region, int32 Seed)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("NoOrbitalWorkwear"))) { return FString(); }
		const FString Cut = OrbitalCut(BodyName, bCrowd);
		if (Cut.IsEmpty()) { return FString(); }
		if (Seed == 0 && Role == TEXT("pilot") && Cut == Role &&
			!FParse::Param(FCommandLine::Get(), TEXT("StandardSuit")) &&
			FPackageName::DoesPackageExist(OrbitalPackage(TEXT("flight_pilot"))))
		{
			return TEXT("flight_pilot");
		}
		// -Wear=broker_ dresses everybody in one line, for looking at it.
		static const FString Everyone = []() { FString Line; FParse::Value(FCommandLine::Get(), TEXT("Wear="), Line); return Line; }();
		if (!Everyone.IsEmpty() && Seed != 0 && FPackageName::DoesPackageExist(OrbitalPackage(Everyone + Cut))) { return Everyone + Cut; }
		if (const FString Dress = FrontierCut(Cut, Role, Region, Seed); !Dress.IsEmpty()) { return Dress; }
		// One uniform for the infirmaries, whoever is in it.
		if (Role == TEXT("medbay_medic") || Role == TEXT("medic"))
		{
			const FString Aid = TEXT("aid_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Aid))) { return Aid; }
		}
		// The watch wears one armour, whoever is in it.
		if (Region != TEXT("ship") && (Role.Contains(TEXT("guard")) || Role == TEXT("watch") || Role == TEXT("security") || Role == TEXT("marine")))
		{
			const FString Watch = TEXT("watch_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Watch))) { return Watch; }
		}
		static const bool bOldCrewDress = FParse::Param(FCommandLine::Get(), TEXT("PriorCrewDress"));
		if (Region == TEXT("ship") && !bOldCrewDress)
		{
			const FString Deck = TEXT("crew_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Deck))) { return Deck; }
		}
		// (The officer's dress is cut for one body, the packet crews' for nine. Everybody else fell back on the old uniforms, which
		// have no figure in the distance: commanders wear the armour of the watch now, captains and lookouts what fits them.)
		static const bool bPriorCommand = FParse::Param(FCommandLine::Get(), TEXT("PriorCommandDress"));
		const auto Fitting = [&Cut](std::initializer_list<const TCHAR*> Lines)
		{
			for (const TCHAR* Line : Lines) { if (const FString Dress = Line+Cut; FPackageName::DoesPackageExist(OrbitalPackage(Dress))) { return Dress; } }
			return FString();
		};
		if (IsFleetOfficer(Role)) { return Cut == TEXT("officer") ? Cut : bPriorCommand ? FString() : Fitting({TEXT("watch_"), TEXT("")}); }
		if (IsPacketCrew(Role)) { return bPriorCommand ? TEXT("packet_")+Cut : Cut == TEXT("officer") ? Cut : Fitting({TEXT("packet_"), TEXT("drifter_"), TEXT("quay_"), TEXT("")}); }
		if ((Role == TEXT("bartender") || Role == TEXT("barkeep") || Role == TEXT("barista")))
		{
			const FString Host = TEXT("host_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Host))) { return Host; }
		}
		static const bool bOldPortSuits = FParse::Param(FCommandLine::Get(), TEXT("PriorPortSuits"));
		if (!bOldPortSuits)
		{
			// Service desks have a uniform for each compatible frame. Resolve
			// from the actual body at both preload and dressing time, with no
			// remapping of the visitor's face, identity or voice.
			const TCHAR* Line = nullptr;
			if (Role == TEXT("dock_master")) { Line = TEXT("quay_"); }
			else if (Role == TEXT("mechanic") || Role == TEXT("engineer") || Role == TEXT("tech")
				|| Role == TEXT("refinery_tech") || Role == TEXT("deck_crew")) { Line = TEXT("shop_"); }
			else if (Role == TEXT("scientist")) { Line = TEXT("folio_"); }
			if (Line)
			{
				const FString Uniform = FString(Line) + Cut;
				if (FPackageName::DoesPackageExist(OrbitalPackage(Uniform))) { return Uniform; }
			}
		}
		if (Region == TEXT("mos_karran"))
		{
			// Market sellers wear the local wrap. Keep a mix of travellers
			// in port clothes and desert clothes, stable across LOD switches.
			const bool bStall = Role.Contains(TEXT("merchant")) || Role == TEXT("trader") || Role == TEXT("leader");
			const bool bVisitor = Role == TEXT("traveller") || Role == TEXT("patron") || Role == TEXT("worker")
				|| Role == TEXT("scrapper") || Role == TEXT("colonist") || Role == TEXT("citizen");
			if (bStall || (bVisitor && (static_cast<uint32>(Seed) * 2654435761u) < 0x8fffffffu))
			{
				const FString LocalCut = TEXT("caravan_") + Cut;
				if (FPackageName::DoesPackageExist(OrbitalPackage(LocalCut))) { return LocalCut; }
			}
		}
		if (Role == TEXT("trader") || Role == TEXT("merchant") || Role == TEXT("shopkeeper"))
		{
			const FString Exchange = TEXT("exchange_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Exchange))) { return Exchange; }
		}
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorTravelCoats"));
		if (!bPrior && (Role == TEXT("traveller") ||
			((Role==TEXT("colonist") || Role==TEXT("citizen")) && (uint32(Seed)&3u)==1u)))
		{
			const FString Coat = TEXT("transit_") + Cut;
			if (FPackageName::DoesPackageExist(OrbitalPackage(Coat))) { return Coat; }
		}
		return Cut;
	}

	bool IsHeavyBuild(const FString& Key)
	{
		return Key.StartsWith(TEXT("crowd_heavyset_"));
	}

	bool HasFittedOutfit(const FString& Key, const FString& BodyName)
	{
		// Four medium bodies fit the original Chaos garments out of the box.
		if (Key.StartsWith(TEXT("crowd_average_")) || Key.StartsWith(TEXT("crowd_heavyset_")))
		{
			return true;
		}
		const FString Cut = OrbitalCut(BodyName, true);
		return !Cut.IsEmpty() && !FParse::Param(FCommandLine::Get(), TEXT("NoOrbitalWorkwear"))
			&& FPackageName::DoesPackageExist(OrbitalPackage(Cut));
	}

	bool HasPopulatedAnimGraph(const UClass* AnimClass)
	{
		if (!AnimClass)
		{
			return false;
		}
		int32 AnimNodePropCount = 0;
		for (TFieldIterator<FStructProperty> PropIt(AnimClass); PropIt; ++PropIt)
		{
			if (const UScriptStruct* Struct = PropIt->Struct)
			{
				if (Struct->GetName().StartsWith(TEXT("AnimNode_")))
				{
					++AnimNodePropCount;
				}
			}
		}
		// An empty UE AnimBP scaffold only carries AnimNode_Root (<= 1); a real compiled
		// PoseSearch / ControlRig / CopyPoseFromMesh AnimGraph has >= 2 AnimNode_* properties.
		return AnimNodePropCount >= 2;
	}

	ESpaceNpcMood ToNpcMood(const ESpaceConversationMood InMood)
	{
		switch (InMood)
		{
		case ESpaceConversationMood::Cheerful:  return ESpaceNpcMood::Cheerful;
		case ESpaceConversationMood::Defensive: return ESpaceNpcMood::Defensive;
		case ESpaceConversationMood::Angry:     return ESpaceNpcMood::Angry;
		default:                                return ESpaceNpcMood::Neutral;
		}
	}

	float CalibratedInnerSquint(const ESpaceConversationMood InMood)
	{
		switch (InMood)
		{
		case ESpaceConversationMood::Cheerful:  return 0.36f;
		case ESpaceConversationMood::Defensive: return 0.28f;
		case ESpaceConversationMood::Angry:     return 0.62f;
		default:                                return 0.05f;
		}
	}

	struct FGroomSpec
	{
		FString Name;
		FString GroomPath;
		FString BindingPath;
		bool bUseCards = true;
		TArray<FString> MaterialPaths;
	};

	struct FOutfitSpec
	{
		FString Name;
		FString AssetPath;
		TArray<FString> MaterialPaths;
	};

	struct FRoleAssets
	{
		FString BlueprintPath;
		FString BodyPath;
		FString FacePath;
		TArray<FString> BodyMaterials;
		TArray<FString> FaceMaterials;
		TArray<FGroomSpec> Grooms;
		TArray<FOutfitSpec> Outfits;
		TArray<FString> HairPaths;
		TArray<FString> GarmentPaths;
		ESpaceCrowdBodyBuild BodyBuild = ESpaceCrowdBodyBuild::FemaleMediumNarrow;
		bool bIsFemale = true;
		bool bIsCrowdSample = false;
		bool bPopulatedFromBP = false;

		bool IsValid() const
		{
			return !BodyPath.IsEmpty() || !BlueprintPath.IsEmpty();
		}
	};

	struct FCastRegistry
	{
		bool bScanned = false;
		bool bSharedGroomPoolsEnsured = false;
		TMap<FString, FRoleAssets> Roles;
		TMap<FString, FRoleAssets> PortraitByBody;
		TArray<FString> CrowdRoleKeys;
		TArray<FGroomSpec> FemaleHairPool;
		TArray<FGroomSpec> MaleHairPool;
		TArray<FGroomSpec> EyebrowPool;
		TArray<FGroomSpec> BeardPool;
		TArray<FGroomSpec> MustachePool;
	};

	FCastRegistry& Registry()
	{
		static FCastRegistry Cache;
		return Cache;
	}

	bool GroomAssetSupportsCards(const UGroomAsset* GroomAsset)
	{
		if (!GroomAsset || !GroomAsset->IsValid() || !GroomAsset->HasGeometryType(EGroomGeometryType::Cards))
		{
			return false;
		}
		const TArray<FHairGroupPlatformData>& Groups = GroomAsset->GetHairGroupsPlatformData();
		for (const FHairGroupPlatformData& GroupData : Groups)
		{
			for (const FHairGroupPlatformData::FCards::FLOD& Lod : GroupData.Cards.LODs)
			{
				if (Lod.IsValid())
				{
					return true;
				}
			}
		}
		return false;
	}

	bool GroomAssetHasUsableStrands(const UGroomAsset* GroomAsset)
	{
		if (!GroomAsset || !GroomAsset->IsValid() || !GroomAsset->HasGeometryType(EGroomGeometryType::Strands))
		{
			return false;
		}
		const TArray<FHairGroupPlatformData>& Groups = GroomAsset->GetHairGroupsPlatformData();
		for (const FHairGroupPlatformData& GroupData : Groups)
		{
			// UE 5.8 MetaHuman Creator OPTIMIZED/MEDIUM trims Strands to 1 single dummy curve
			// (CurveCount <= 1, see UE 5.8 GroomComponent.cpp:2146) and authors real 3D hair in Cards.
			if (GroupData.Strands.HasValidData() && GroupData.Strands.BulkData.Header.CurveCount > 1)
			{
				return true;
			}
		}
		return false;
	}

	int32 FirstValidCardsLodIndex(const UGroomAsset* GroomAsset)
	{
		if (!GroomAsset || !GroomAsset->IsValid())
		{
			return INDEX_NONE;
		}
		const TArray<FHairGroupPlatformData>& Groups = GroomAsset->GetHairGroupsPlatformData();
		for (const FHairGroupPlatformData& GroupData : Groups)
		{
			for (int32 LodIdx = 0; LodIdx < GroupData.Cards.LODs.Num(); ++LodIdx)
			{
				if (GroupData.Cards.LODs[LodIdx].IsValid())
				{
					return LodIdx;
				}
			}
		}
		return INDEX_NONE;
	}

#include "SpaceResidentHair.inl"

	bool IsDefaultUnderwearGarmentPath(const FString& AssetPath)
	{
		if (AssetPath.IsEmpty())
		{
			return true;
		}
		const FString Lower = AssetPath.ToLower();
		// MetaHuman Creator UE_DEFAULT_GARMENT exports white T-shirt + white shorts as MHC_<role>_Outfits
		// or DefaultGarment. Never treat these plain underwear placeholders as bespoke hero outfits.
		return Lower.Contains(TEXT("defaultgarment"))
			|| Lower.Contains(TEXT("_outfits"))
			|| Lower.EndsWith(TEXT("/outfits"));
	}

	bool IsEyebrowGroom(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("eyebrow")) || LowerName.Contains(TEXT("brow"));
	}

	bool IsBeardGroom(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("beard")) || LowerName.Contains(TEXT("goatee"));
	}

	bool IsMustacheGroom(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("mustache"));
	}

	bool IsHeadHairGroom(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("hair")) && !IsEyebrowGroom(LowerName)
			&& !IsBeardGroom(LowerName) && !IsMustacheGroom(LowerName)
			&& !LowerName.Contains(TEXT("lash")) && !LowerName.Contains(TEXT("fuzz"));
	}

	void AddUniqueGroomToPool(TArray<FGroomSpec>& Pool, const FGroomSpec& Spec)
	{
		if (Spec.GroomPath.IsEmpty())
		{
			return;
		}
		for (const FGroomSpec& Existing : Pool)
		{
			if (Existing.GroomPath.Equals(Spec.GroomPath, ESearchCase::IgnoreCase))
			{
				return;
			}
		}
		Pool.Add(Spec);
	}

	void HarvestRoleGroomsIntoPools(const FRoleAssets& RoleAssets, FCastRegistry& Cache)
	{
		for (const FGroomSpec& GSpec : RoleAssets.Grooms)
		{
			const FString CombinedLower = (GSpec.Name + TEXT("_") + GSpec.GroomPath).ToLower();
			if (IsEyebrowGroom(CombinedLower))
			{
				AddUniqueGroomToPool(Cache.EyebrowPool, GSpec);
			}
			else if (IsBeardGroom(CombinedLower))
			{
				AddUniqueGroomToPool(Cache.BeardPool, GSpec);
			}
			else if (IsMustacheGroom(CombinedLower))
			{
				AddUniqueGroomToPool(Cache.MustachePool, GSpec);
			}
			else if (IsHeadHairGroom(CombinedLower))
			{
				if (RoleAssets.bIsFemale)
				{
					AddUniqueGroomToPool(Cache.FemaleHairPool, GSpec);
				}
				else
				{
					AddUniqueGroomToPool(Cache.MaleHairPool, GSpec);
				}
			}
		}
	}

	bool IsCrowdOutfitPieceAllowed(const TCHAR* OutfitId)
	{
		if (!OutfitId || OutfitId[0] == TCHAR('\0'))
		{
			return false;
		}
		// Exclude OA_TshirtLngSlv & OA_TshirtTkPushCufSlv: their CA_* assets reference broken
		// M_fabric_simpler.uasset (missing material functions -> Failed to compile on SF_VULKAN_SM6).
		// Exclude OA_Jeans_slm: ultra-narrow slim-fit jeans cause severe knee/shin skin poke-through
		// on NormalWeight MetaHuman bodies.
		if (FCString::Stricmp(OutfitId, TEXT("OA_TshirtLngSlv")) == 0
			|| FCString::Stricmp(OutfitId, TEXT("OA_TshirtTkPushCufSlv")) == 0
			|| FCString::Stricmp(OutfitId, TEXT("OA_Jeans_slm")) == 0)
		{
			return false;
		}
		return true;
	}

	FLinearColor SanitizeNaturalHairColor(const FLinearColor& InColor)
	{
		// Guarantee realistic natural human hair tones (jet black, dark brown, chestnut, auburn,
		// muted blonde, ash brown, silver-grey) — never neon purple, pink, green, or cyan.
		const float R = FMath::Clamp(InColor.R, 0.03f, 0.62f);
		const float G = FMath::Clamp(InColor.G, 0.025f, FMath::Min(R, 0.58f));
		const float B = FMath::Clamp(InColor.B, 0.02f, FMath::Min(G, 0.56f));
		return FLinearColor(R, G, B, 1.0f);
	}

	// The tints above are what hair looks like in the light. The fibre itself is far darker: black hair returns one per
	// cent, chestnut five, blonde a quarter.
	FLinearColor HairPigment(const FLinearColor& Tint)
	{
		const auto Fibre = [](const float C) { return FMath::Clamp(.8f*FMath::Pow(C, 1.6f), .006f, .38f); };
		const FLinearColor Safe = SanitizeNaturalHairColor(Tint);
		return FLinearColor(Fibre(Safe.R), Fibre(Safe.G), Fibre(Safe.B), 1.f);
	}
	// Grey of 0 to 1. A quarter of every head was left to a brown melanin, which made the oldest people straw blond.
	float Silvered(const float GreyAmount)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSilver"));
		return bPrior ? 0.f : FMath::Clamp(GreyAmount/.78f, 0.f, 1.f);
	}
	bool OwnHairColour()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorHairColour"));
		return !bPrior;
	}

	void InferRoleGenderAndBuild(const FString& RoleKey, const FRoleAssets& Assets, bool& bOutIsFemale, ESpaceCrowdBodyBuild& OutBuild)
	{
		const FString Lower = RoleKey.ToLower();
		// Explicit male cast.json roles + any role carrying a beard/mustache groom
		bool bHasFacialHair = false;
		for (const FGroomSpec& GSpec : Assets.Grooms)
		{
			const FString Combined = (GSpec.Name + TEXT("_") + GSpec.GroomPath).ToLower();
			if (IsBeardGroom(Combined) || IsMustacheGroom(Combined))
			{
				bHasFacialHair = true;
				break;
			}
		}
		const bool bMaleRole = bHasFacialHair
			|| Lower.Contains(TEXT("dock_master")) || Lower.Contains(TEXT("guard"))
			|| Lower.Contains(TEXT("engineer")) || Lower.Contains(TEXT("colonist"))
			|| Lower.Contains(TEXT("meridian_citizen_a")) || Lower.Contains(TEXT("cargo_loader"))
			|| Lower.Contains(TEXT("shuttle_captain")) || Lower.Contains(TEXT("marine_trooper"))
			|| Lower.Contains(TEXT("citadel_commander")) || Lower.Contains(TEXT("miner_foreman"))
			|| Lower.Contains(TEXT("bartender")) || Lower.Contains(TEXT("raider"))
			|| Lower.Contains(TEXT("smuggler"));
		bOutIsFemale = !bMaleRole;
		const bool bHeavy = Lower.Contains(TEXT("dock_master")) || Lower.Contains(TEXT("cargo_loader"))
			|| Lower.Contains(TEXT("miner_foreman")) || Lower.Contains(TEXT("heavyset"));
		if (bOutIsFemale)
		{
			OutBuild = bHeavy ? ESpaceCrowdBodyBuild::FemaleMediumOverweight : ESpaceCrowdBodyBuild::FemaleMediumNarrow;
		}
		else
		{
			OutBuild = bHeavy ? ESpaceCrowdBodyBuild::MaleMediumOverweight : ESpaceCrowdBodyBuild::MaleMediumNarrow;
		}
	}

	uint32 MixAppearanceHash(uint32 Value);

	FString NormalizeObjectPath(const FString& RawPath)
	{
		if (RawPath.IsEmpty())
		{
			return FString();
		}
		if (RawPath.Contains(TEXT(".")))
		{
			return RawPath;
		}
		const FString AssetName = FPaths::GetBaseFilename(RawPath);
		return RawPath + TEXT(".") + AssetName;
	}

	bool HasCrowdContentMount()
	{
		static const bool bMounted = []()
		{
			const FString Root(TEXT("/MetaHumanCrowdContent/"));
			if (!FPackageName::MountPointExists(Root) && FPlatformProperties::RequiresCookedData())
			{
				// Content-only optional plugins can be in the container without a
				// runtime module to mount them. Require the actual staged descriptor.
				const FString Dir = FPaths::ProjectPluginsDir() / TEXT("MetaHumanCrowdContent");
				if (FPaths::FileExists(Dir / TEXT("MetaHumanCrowdContent.uplugin")))
				{
					FPackageName::RegisterMountPoint(Root, Dir / TEXT("Content/"));
				}
			}
			const bool bFound = FPackageName::MountPointExists(Root);
			UE_LOG(LogSpaceMetaHuman, Display, TEXT("[MetaHuman] crowd content root mounted=%d"), bFound);
			return bFound;
		}();
		return bMounted;
	}

	bool SafeDoesPackageExist(const FString& PackagePath)
	{
		if (PackagePath.IsEmpty())
		{
			return false;
		}
		if (PackagePath.StartsWith(TEXT("/MetaHumanCrowdContent/")) && !HasCrowdContentMount())
		{
			return false;
		}
		return FPackageName::DoesPackageExist(PackagePath);
	}

	template <typename TAsset>
	TAsset* LoadAssetSafe(const FString& RawPath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigAsset);
		if (RawPath.IsEmpty())
		{
			return nullptr;
		}
		const FString ObjectPath = NormalizeObjectPath(RawPath);
		const FString PackagePath = FPackageName::ObjectPathToPackageName(ObjectPath);
		if (!SafeDoesPackageExist(PackagePath))
		{
			return nullptr;
		}
		return LoadObject<TAsset>(nullptr, *ObjectPath);
	}

	// High assemblies supply skin maps for the same authored face. Retain
	// the shipped head, animated detail, skeletal LODs, eyes and bindings.
	namespace FaceScans
	{
		constexpr const TCHAR* Mount = TEXT("/MetaHumanCrowdContent/Characters/Assembled/");
		struct FMap
		{
			const TCHAR* Param;
			const TCHAR* Texture;
			int32 Width;
		};
		constexpr FMap Maps[] = {
			{TEXT("Basecolor Baked VT"), TEXT("T_Head_BC_VT"), 2048},
			{TEXT("Normal Baked VT"), TEXT("T_Head_N_VT"), 4096},
			{TEXT("SRMF Baked VT"), TEXT("T_Head_SRMF_VT"), 4096}
		};

		FString Match(const FString& Path)
		{
			static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("AuthoredCrowdSkin"));
			if (!bEnabled || !Path.StartsWith(Mount)) { return {}; }
			FString Head, Suffix;
			if (!Path.Mid(FCString::Strlen(Mount)).Split(TEXT("/Face/"), &Head, &Suffix)
				|| Head.IsEmpty() || Head.Contains(TEXT("/"))) { return {}; }
			return Head;
		}

		FString Root(const FString& Head)
		{
			return FString(TEXT("/Game/Characters/People/FaceScans/")) + Head + TEXT("/");
		}

		void Apply(UMaterialInstanceDynamic* Target)
		{
			const UMaterialInterface* Parent = Target->Parent.Get();
			if (!Parent || !Parent->GetName().StartsWith(TEXT("MI_Face_Skin_Baked_LOD"))) { return; }
			const FString Head = Match(Parent->GetOutermost()->GetName());
			if (Head.IsEmpty()) { return; }
			const FString Shipped = FString(Mount) + Head + TEXT("/Face/Baked/");
			const FString Source = Root(Head);
			UTexture2D* Resolved[static_cast<uint32>(UE_ARRAY_COUNT(Maps))] = {};
			// Only override complete, matching sets. Incomplete editor content
			// and LODs with custom materials retain the original authored maps.
			for (uint32 i = 0; i < static_cast<uint32>(UE_ARRAY_COUNT(Maps)); ++i)
			{
				const FMap& Map = Maps[i];
				UTexture* Existing = nullptr;
				if (!Parent->GetTextureParameterValue(FMaterialParameterInfo(Map.Param), Existing)
					|| !Existing || Existing->GetOutermost()->GetName() != Shipped + Map.Texture)
				{
					return;
				}
				Resolved[i] = LoadAssetSafe<UTexture2D>(Source + Map.Texture);
				if (!Resolved[i] || Resolved[i]->GetSizeX() != Map.Width || Resolved[i]->GetSizeY() != Map.Width
					|| Resolved[i]->SRGB != Existing->SRGB)
				{
					return;
				}
			}
			for (uint32 i = 0; i < static_cast<uint32>(UE_ARRAY_COUNT(Maps)); ++i)
			{
				Target->SetTextureParameterValue(Maps[i].Param, Resolved[i]);
			}
			static TSet<FString> Logged;
			const FString Key = Head + TEXT("/") + Parent->GetName();
			if (!Logged.Contains(Key))
			{
				Logged.Add(Key);
				UE_LOG(LogSpaceMetaHuman, Display, TEXT("[face-scans] %s BC=%d N=%d SRMF=%d"),
					*Key, Resolved[0]->GetSizeX(), Resolved[1]->GetSizeX(), Resolved[2]->GetSizeX());
			}
		}
	}

	// Six heads looked barely twenty. Their skin comes with the lines, pores and spots of older heads instead (Tools/unreal/age_faces.py).
	const TPair<FName, const TCHAR*> AgedMaps[] = {{TEXT("Basecolor Baked VT"), TEXT("BC")}, {TEXT("Normal Baked VT"), TEXT("N")}};

	FString AgedMap(const FString& From, const TCHAR* Kind)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorYoungFaces"));
		static const TCHAR* const AgedHeads[] = {TEXT("MHC_pilot"), TEXT("MHC_mechanic"), TEXT("ShortFemale_Head01"), TEXT("AverageFemale_Head01"),
			TEXT("AverageFemale_Head02"), TEXT("ShortMale_Head01")};
		if (bPrior) { return {}; }
		for (const TCHAR* Head : AgedHeads)
		{
			if (From.Contains(FString(TEXT("/"))+Head+TEXT("/Face/"))) { return FString::Printf(TEXT("/Game/Characters/People/AgedFaces/%s/T_Head_%s_VT"), Head, Kind); }
		}
		// Five of the crowd have the relief of skin but a colour map too small for pores and freckles, so a forehead in the sun was wax: the same colour, finer.
		static const bool bPriorGrain = FParse::Param(FCommandLine::Get(), TEXT("PriorSkinGrain"));
		static const TCHAR* const PlainHeads[] = {TEXT("AverageMale_Head02"), TEXT("ShortMale_Head02"), TEXT("TallMale_Head01"), TEXT("TallMale_Head02"), TEXT("ShortFemale_Head02")};
		if (bPriorGrain || FCString::Strcmp(Kind, TEXT("BC")) != 0) { return {}; }
		static TMap<FString, bool> There;
		for (const TCHAR* Head : PlainHeads)
		{
			if (!From.Contains(FString(TEXT("/"))+Head+TEXT("/Face/"))) { continue; }
			const FString Package = FString::Printf(TEXT("/Game/Characters/People/AgedFaces/%s/T_Head_BC_VT"), Head);
			const bool* Known = There.Find(Package);
			return (Known ? *Known : There.Add(Package, SafeDoesPackageExist(Package))) ? Package : FString();
		}
		return {};
	}

	void AgeSkin(UMaterialInstanceDynamic* Target)
	{
		const UMaterialInterface* Parent = Target ? Target->Parent.Get() : nullptr;
		const FString From = Parent ? Parent->GetOutermost()->GetName() : FString();
		UTexture2D* Maps[static_cast<uint32>(UE_ARRAY_COUNT(AgedMaps))] = {};
		for (uint32 i = 0; i < static_cast<uint32>(UE_ARRAY_COUNT(AgedMaps)); ++i)
		{
			const FString Path = AgedMap(From, AgedMaps[i].Value);
			UTexture* Now = nullptr;
			if (i > 0 && Path.IsEmpty()) { continue; }      // (finer colour alone)
			// (The farthest steps share one small map: nobody sees a line there.)
			if (Path.IsEmpty() || !Parent->GetTextureParameterValue(FMaterialParameterInfo(AgedMaps[i].Key), Now) || !Now || Now->GetName().Contains(TEXT("LOD5to7"))) { return; }
			Maps[i] = LoadAssetSafe<UTexture2D>(Path);
			if (!Maps[i] || Maps[i]->SRGB != Now->SRGB) { return; }
		}
		for (uint32 i = 0; i < static_cast<uint32>(UE_ARRAY_COUNT(AgedMaps)); ++i) { if (Maps[i]) { Target->SetTextureParameterValue(AgedMaps[i].Key, Maps[i]); } }
		static TSet<FString> Told;
		if (!Told.Contains(From)) { Told.Add(From); UE_LOG(LogSpaceMetaHuman, Display, TEXT("[aged-face] %s"), *From); }
	}

	// Fifteen heads wear a skin made for some way off, without pores: at talking distance they looked like wax. Each has a child of that skin
	// with the pores on (Tools/unreal/import_close_faces.py; the switch cannot be set in a running game). -PriorSkinRelief: as before.
	UMaterialInterface* CloseSkin(UMaterialInterface* Worn)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSkinRelief"));
		const UMaterialInstanceDynamic* Made = Cast<UMaterialInstanceDynamic>(Worn);
		const UMaterialInterface* From = Made ? Made->Parent.Get() : Worn;
		if (bPrior || !From) { return Worn; }
		const FString Path = From->GetOutermost()->GetName();
		FString Head, Name;
		const bool bHigh = Path.StartsWith(TEXT("/Game/Portraits/High/MHC_"));
		if (!(bHigh || Path.StartsWith(TEXT("/Game/MetaHumans/MHC_"))) || !Path.Split(TEXT("/Face/Materials/"), &Head, &Name)
			|| !(Name == TEXT("MI_Face_Skin_Baked_LOD3_VT") || Name == TEXT("MI_Face_Skin_Baked_LOD1_VT"))) { return Worn; }
		const FString Own = TEXT("/Game/Characters/People/CloseSkin/")+FString(bHigh ? TEXT("High/") : TEXT(""))+FPackageName::GetShortName(Head)+TEXT("/Face/")+Name;
		UMaterialInterface* Skin = LoadAssetSafe<UMaterialInterface>(Own);
		static TSet<FString> Told;
		if (!Told.Contains(Path)) { Told.Add(Path); UE_LOG(LogSpaceMetaHuman, Display, TEXT("[pores] %s: %s"), *Path, Skin ? TEXT("on") : TEXT("no skin of its own")); }
		return Skin ? Skin : Worn;
	}

	// The close-up portraits came without their expression maps: the six files are there, but solid black. The skin adds
	// each one less a half, so every blink and frown pulled the lids and brow down to black. A flat half changes nothing.
	void CalmBlankExpressions(UMaterialInstanceDynamic* Target)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLids"));
		const UMaterialInterface* Parent = Target ? Target->Parent.Get() : nullptr;
		if (bPrior || !Parent) { return; }
		static const FName Maps[] = {TEXT("Basecolor Animated Delta cm1"), TEXT("Basecolor Animated Delta cm2"), TEXT("Basecolor Animated Delta cm3"),
			TEXT("Normal Animated Delta wm1"), TEXT("Normal Animated Delta wm2"), TEXT("Normal Animated Delta wm3")};
		static TStrongObjectPtr<UTexture2D> Half;
		for (const FName Map : Maps)
		{
			UTexture* Now = nullptr;
			if (!Parent->GetTextureParameterValue(FMaterialParameterInfo(Map), Now) || !Now
				|| !Now->GetOutermost()->GetName().StartsWith(TEXT("/Game/Portraits/High/MHC_"))) { continue; }
			if (!Half.IsValid())
			{
				constexpr int32 Side = 4;
				UTexture2D* Made = UTexture2D::CreateTransient(Side, Side, PF_FloatRGBA, TEXT("T_NoExpression"));
				if (!Made) { return; }
				Made->SRGB = false;
				Made->CompressionSettings = TC_HDR;
				Made->NeverStream = true;
				FTexture2DMipMap& Mip = Made->GetPlatformData()->Mips[0];
				FFloat16Color* Pixels = static_cast<FFloat16Color*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
				for (int32 i = 0; i < Side*Side; ++i) { Pixels[i] = FFloat16Color(FLinearColor(.5f, .5f, .5f, 1.f)); }
				Mip.BulkData.Unlock();
				Made->UpdateResource();
				Half.Reset(Made);
			}
			Target->SetTextureParameterValue(Map, Half.Get());
		}
	}

	void ApplyMaterialOverrides(UMeshComponent* Comp, const TArray<FString>& MaterialPaths)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigApplySlots);
		if (!Comp)
		{
			return;
		}
		for (int32 i = 0; i < MaterialPaths.Num(); ++i)
		{
			if (MaterialPaths[i].IsEmpty())
			{
				continue;
			}
			if (UMaterialInterface* Mat = LoadAssetSafe<UMaterialInterface>(MaterialPaths[i]))
			{
				Comp->SetMaterial(i, Mat);
			}
		}
	}

	bool IsHairName(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("hair")) || LowerName.Contains(TEXT("eyebrow")) || LowerName.Contains(TEXT("brow"))
			|| LowerName.Contains(TEXT("beard")) || LowerName.Contains(TEXT("lash")) || LowerName.Contains(TEXT("mustache"))
			|| LowerName.Contains(TEXT("fuzz"));
	}

	bool IsBodyName(const FString& LowerName)
	{
		return LowerName.Contains(TEXT("body")) || LowerName.Contains(TEXT("m_med")) || LowerName.Contains(TEXT("f_med"))
			|| LowerName.Contains(TEXT("m_tal")) || LowerName.Contains(TEXT("f_tal")) || LowerName.Contains(TEXT("m_srt"))
			|| LowerName.Contains(TEXT("f_srt")) || LowerName.Contains(TEXT("_nrw_")) || LowerName.Contains(TEXT("_ovw_"));
	}

	void ClassifyMeshPath(const FString& AssetName, const FString& ObjectPath, FRoleAssets& OutAssets)
	{
		const FString LowerName = AssetName.ToLower();
		if (LowerName.Contains(TEXT("face")))
		{
			if (OutAssets.FacePath.IsEmpty() || !LowerName.Contains(TEXT("lod")))
			{
				OutAssets.FacePath = ObjectPath;
			}
		}
		else if (IsHairName(LowerName))
		{
			OutAssets.HairPaths.AddUnique(ObjectPath);
		}
		else if (IsBodyName(LowerName))
		{
			if (OutAssets.BodyPath.IsEmpty() || LowerName.Contains(TEXT("body")))
			{
				OutAssets.BodyPath = ObjectPath;
			}
		}
		else
		{
			OutAssets.GarmentPaths.AddUnique(ObjectPath);
		}
	}

	void CollectComponentMaterials(const UMeshComponent* MeshComp, TArray<FString>& OutMats)
	{
		OutMats.Reset();
		if (!MeshComp)
		{
			return;
		}
		for (const TObjectPtr<UMaterialInterface>& Mat : MeshComp->OverrideMaterials)
		{
			OutMats.Add(Mat ? Mat->GetPathName() : FString());
		}
	}

	void PopulateFromBlueprint(FRoleAssets& InOutAssets)
	{
		if (InOutAssets.bPopulatedFromBP || InOutAssets.BlueprintPath.IsEmpty())
		{
			return;
		}
		const bool bHasAllAlready = !InOutAssets.BodyPath.IsEmpty() && !InOutAssets.FacePath.IsEmpty()
			&& (!InOutAssets.Grooms.IsEmpty() || !InOutAssets.HairPaths.IsEmpty())
			&& (!InOutAssets.Outfits.IsEmpty() || !InOutAssets.GarmentPaths.IsEmpty());
		if (bHasAllAlready)
		{
			InOutAssets.bPopulatedFromBP = true;
			return;
		}
		InOutAssets.bPopulatedFromBP = true;

		FString ClassPath = NormalizeObjectPath(InOutAssets.BlueprintPath);
		if (!ClassPath.EndsWith(TEXT("_C")))
		{
			ClassPath += TEXT("_C");
		}
		const FString PackagePath = FPackageName::ObjectPathToPackageName(ClassPath);
		if (!SafeDoesPackageExist(PackagePath))
		{
			return;
		}
		UClass* BpClass = StaticLoadClass(AActor::StaticClass(), nullptr, *ClassPath);
		if (!BpClass)
		{
			return;
		}

		TArray<UActorComponent*> AllComps;
		if (const AActor* DefaultActor = BpClass->GetDefaultObject<AActor>())
		{
			DefaultActor->GetComponents<UActorComponent>(AllComps);
		}
		if (const UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(BpClass))
		{
			if (BPGC->SimpleConstructionScript)
			{
				for (const USCS_Node* Node : BPGC->SimpleConstructionScript->GetAllNodes())
				{
					if (Node && Node->ComponentTemplate)
					{
						AllComps.AddUnique(Node->ComponentTemplate);
					}
				}
			}
		}

		const bool bCollectGrooms = InOutAssets.Grooms.IsEmpty();
		const bool bCollectOutfits = InOutAssets.Outfits.IsEmpty();

		for (UActorComponent* Comp : AllComps)
		{
			if (!Comp)
			{
				continue;
			}
			const FString CompName = Comp->GetName();
			if (const USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Comp))
			{
				const USkeletalMesh* MeshAsset = SkelComp->GetSkeletalMeshAsset();
				if (!MeshAsset)
				{
					continue;
				}
				const FString CompLabel = CompName + TEXT("_") + MeshAsset->GetName();
				const FString LowerComp = CompName.ToLower();
				if (LowerComp.Contains(TEXT("face")))
				{
					if (InOutAssets.FacePath.IsEmpty())
					{
						InOutAssets.FacePath = MeshAsset->GetPathName();
					}
					if (InOutAssets.FaceMaterials.IsEmpty())
					{
						CollectComponentMaterials(SkelComp, InOutAssets.FaceMaterials);
					}
				}
				else if (LowerComp.Contains(TEXT("body")))
				{
					if (InOutAssets.BodyPath.IsEmpty())
					{
						InOutAssets.BodyPath = MeshAsset->GetPathName();
					}
					if (InOutAssets.BodyMaterials.IsEmpty())
					{
						CollectComponentMaterials(SkelComp, InOutAssets.BodyMaterials);
					}
				}
				else
				{
					ClassifyMeshPath(CompLabel, MeshAsset->GetPathName(), InOutAssets);
				}
			}
			else if (bCollectGrooms && Comp->IsA<UGroomComponent>())
			{
				const UGroomComponent* GroomComp = CastChecked<UGroomComponent>(Comp);
				if (!GroomComp->GroomAsset)
				{
					continue;
				}
				FGroomSpec Spec;
				Spec.Name = CompName;
				Spec.GroomPath = GroomComp->GroomAsset->GetPathName();
				Spec.BindingPath = GroomComp->BindingAsset ? GroomComp->BindingAsset->GetPathName() : FString();
				Spec.bUseCards = GroomComp->bUseCards;
				CollectComponentMaterials(GroomComp, Spec.MaterialPaths);
				InOutAssets.Grooms.Add(MoveTemp(Spec));
			}
			else if (bCollectOutfits && Comp->IsA<UChaosClothComponent>())
			{
				const UChaosClothComponent* ClothComp = CastChecked<UChaosClothComponent>(Comp);
				const UChaosClothAssetBase* ClothAsset = ClothComp->GetAsset();
				if (!ClothAsset)
				{
					continue;
				}
				FOutfitSpec Spec;
				Spec.Name = CompName;
				Spec.AssetPath = ClothAsset->GetPathName();
				CollectComponentMaterials(ClothComp, Spec.MaterialPaths);
				InOutAssets.Outfits.Add(MoveTemp(Spec));
			}
		}
	}

	void ReadStringArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, TArray<FString>& OutArr)
	{
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (Obj.IsValid() && Obj->TryGetArrayField(Field, Arr) && Arr)
		{
			for (const TSharedPtr<FJsonValue>& Val : *Arr)
			{
				OutArr.Add(Val.IsValid() ? Val->AsString() : FString());
			}
		}
	}

	void ReadGrooms(const TSharedPtr<FJsonObject>& RoleObj, FRoleAssets& Assets)
	{
		const TArray<TSharedPtr<FJsonValue>>* GroomsArr = nullptr;
		if (RoleObj->TryGetArrayField(TEXT("grooms"), GroomsArr) && GroomsArr)
		{
			for (const TSharedPtr<FJsonValue>& Val : *GroomsArr)
			{
				const TSharedPtr<FJsonObject> GObj = Val.IsValid() ? Val->AsObject() : nullptr;
				if (!GObj.IsValid())
				{
					continue;
				}
				FGroomSpec GSpec;
				GObj->TryGetStringField(TEXT("name"), GSpec.Name);
				GObj->TryGetStringField(TEXT("groom"), GSpec.GroomPath);
				GObj->TryGetStringField(TEXT("binding"), GSpec.BindingPath);
				GObj->TryGetBoolField(TEXT("use_cards"), GSpec.bUseCards);
				ReadStringArray(GObj, TEXT("materials"), GSpec.MaterialPaths);
				if (!GSpec.GroomPath.IsEmpty())
				{
					Assets.Grooms.Add(MoveTemp(GSpec));
				}
			}
		}
	}

	// Keep the everyday body, outfit weights, voice and cast identity.
	// A higher resolution face needs its own matching groom roots. Only
	// opt in complete sets, and never donate them to the shared hair pool.
	void ReadPortraits(FCastRegistry& Cache)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("StandardHeads"))) { return; }
		FString Data;
		TSharedPtr<FJsonObject> Table;
		const FString Path = FPaths::ProjectContentDir() / TEXT("Data/Portraits.json");
		if (!FFileHelper::LoadFileToString(Data,*Path) ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data),Table) || !Table) { return; }
		const auto Available = [](const FString& Object)
		{
			return !Object.IsEmpty() && SafeDoesPackageExist(FPackageName::ObjectPathToPackageName(Object));
		};
		for (const auto& Pair : Table->Values)
		{
			const auto* Normal = Cache.Roles.Find(FString(Pair.Key));
			const auto Row = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
			if (!Normal || Normal->bIsCrowdSample || Normal->BodyPath.IsEmpty() || !Row) { continue; }
			FString Head, Match;
			if (!Row->TryGetStringField(TEXT("face"),Head) || !Available(Head) ||
				!Row->TryGetStringField(TEXT("from"),Match) || Match != Normal->FacePath) { continue; }
			FRoleAssets Detail = *Normal;
			Detail.FacePath = Head;
			Detail.FaceMaterials.Reset();
			Detail.Grooms.Reset();
			Detail.HairPaths.Reset();
			ReadStringArray(Row,TEXT("face_materials"),Detail.FaceMaterials);
			ReadStringArray(Row,TEXT("hair"),Detail.HairPaths);
			ReadGrooms(Row,Detail);
			bool bReady = Detail.Grooms.Num() >= Normal->Grooms.Num();
			for (const auto& Groom : Detail.Grooms)
			{
				bReady &= Available(Groom.GroomPath) && Available(Groom.BindingPath);
				for (const auto& Slot : Groom.MaterialPaths) { bReady &= Slot.IsEmpty() || Available(Slot); }
			}
			for (const auto& Slot : Detail.FaceMaterials) { bReady &= Slot.IsEmpty() || Available(Slot); }
			for (const auto& Mesh : Detail.HairPaths) { bReady &= Available(Mesh); }
			if (!bReady) { continue; }
			Detail.bPopulatedFromBP = true;
			Cache.PortraitByBody.Add(Detail.BodyPath,Detail);
			UE_LOG(LogSpaceMetaHuman,Display,TEXT("[portrait] %s with %d fitted grooms"),*Head,Detail.Grooms.Num());
		}
	}

	void ScanCast()
	{
		FCastRegistry& Cache = Registry();
		if (Cache.bScanned)
		{
			return;
		}
		Cache.bScanned = true;

		// 1. Fast path: read Content/MetaHumans/cast.json written by Tools/unreal/build_metahumans.py.
		FString JsonText;
		TSharedPtr<FJsonObject> Root;
		const FString ManifestPath = FPaths::ProjectContentDir() / TEXT("MetaHumans/cast.json");
		if (FFileHelper::LoadFileToString(JsonText, *ManifestPath)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root)
			&& Root.IsValid())
		{
			const TSharedPtr<FJsonObject>* RolesObj = nullptr;
			if (Root->TryGetObjectField(TEXT("roles"), RolesObj) && RolesObj && RolesObj->IsValid())
			{
				for (const auto& Pair : (*RolesObj)->Values)
				{
					const TSharedPtr<FJsonObject> RoleObj = Pair.Value.IsValid() ? Pair.Value->AsObject() : nullptr;
					if (!RoleObj.IsValid())
					{
						continue;
					}
					bool bBuilt = false;
					if (!RoleObj->TryGetBoolField(TEXT("built"), bBuilt) || !bBuilt)
					{
						continue;
					}
					FRoleAssets Assets;
					RoleObj->TryGetStringField(TEXT("blueprint"), Assets.BlueprintPath);
					RoleObj->TryGetStringField(TEXT("body"), Assets.BodyPath);
					RoleObj->TryGetStringField(TEXT("face"), Assets.FacePath);
					ReadStringArray(RoleObj, TEXT("body_materials"), Assets.BodyMaterials);
					ReadStringArray(RoleObj, TEXT("face_materials"), Assets.FaceMaterials);

					ReadGrooms(RoleObj, Assets);

					const TArray<TSharedPtr<FJsonValue>>* OutfitsArr = nullptr;
					if (RoleObj->TryGetArrayField(TEXT("outfits"), OutfitsArr) && OutfitsArr)
					{
						for (const TSharedPtr<FJsonValue>& Val : *OutfitsArr)
						{
							const TSharedPtr<FJsonObject> OObj = Val.IsValid() ? Val->AsObject() : nullptr;
							if (!OObj.IsValid())
							{
								continue;
							}
							FOutfitSpec OSpec;
							OObj->TryGetStringField(TEXT("name"), OSpec.Name);
							OObj->TryGetStringField(TEXT("asset"), OSpec.AssetPath);
							ReadStringArray(OObj, TEXT("materials"), OSpec.MaterialPaths);
							if (!OSpec.AssetPath.IsEmpty())
							{
								Assets.Outfits.Add(MoveTemp(OSpec));
							}
						}
					}

					const TArray<TSharedPtr<FJsonValue>>* HairArr = nullptr;
					if (RoleObj->TryGetArrayField(TEXT("hair"), HairArr) && HairArr)
					{
						for (const TSharedPtr<FJsonValue>& Val : *HairArr)
						{
							if (Val.IsValid() && !Val->AsString().IsEmpty())
							{
								Assets.HairPaths.AddUnique(Val->AsString());
							}
						}
					}
					const TArray<TSharedPtr<FJsonValue>>* GarmentArr = nullptr;
					if (RoleObj->TryGetArrayField(TEXT("garments"), GarmentArr) && GarmentArr)
					{
						for (const TSharedPtr<FJsonValue>& Val : *GarmentArr)
						{
							if (Val.IsValid() && !Val->AsString().IsEmpty())
							{
								Assets.GarmentPaths.AddUnique(Val->AsString());
							}
						}
					}
					if (Assets.IsValid())
					{
						Cache.Roles.Add(FString(Pair.Key).ToLower(), MoveTemp(Assets));
					}
				}
			}
		}

		// 2. Fallback / supplement: scan /Game/MetaHumans via Asset Registry for any assembled folders.
		if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry"))
			|| FModuleManager::Get().LoadModule(TEXT("AssetRegistry")) != nullptr)
		{
			IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
			AssetRegistry.ScanPathsSynchronous({FString(MetaHumanRoot)});
			TArray<FAssetData> FoundAssets;
			AssetRegistry.GetAssetsByPath(FName(MetaHumanRoot), FoundAssets, true);
			const FTopLevelAssetPath SkelMeshClass = USkeletalMesh::StaticClass()->GetClassPathName();
			for (const FAssetData& Data : FoundAssets)
			{
				const FString PkgPath = Data.PackagePath.ToString();
				FString Remainder;
				if (!PkgPath.Split(TEXT("/Game/MetaHumans/"), nullptr, &Remainder))
				{
					continue;
				}
				FString FolderName = Remainder;
				int32 SlashIdx = INDEX_NONE;
				if (Remainder.FindChar(TEXT('/'), SlashIdx))
				{
					FolderName = Remainder.Left(SlashIdx);
				}
				if (FolderName.IsEmpty() || FolderName.Equals(TEXT("Common"), ESearchCase::IgnoreCase)
					|| FolderName.StartsWith(TEXT("_")))
				{
					continue;
				}
				FString RoleKey = FolderName.ToLower();
				if (RoleKey.StartsWith(TEXT("mhc_")))
				{
					RoleKey.RightChopInline(4);
				}
				if (Cache.Roles.Contains(RoleKey))
				{
					continue;
				}
				const FString ObjPath = Data.GetSoftObjectPath().ToString();
				const FString AssetName = Data.AssetName.ToString();
				if (Data.AssetClassPath == SkelMeshClass)
				{
					ClassifyMeshPath(AssetName, ObjPath, Cache.Roles.FindOrAdd(RoleKey));
				}
				else if (AssetName.StartsWith(TEXT("BP_"), ESearchCase::IgnoreCase))
				{
					Cache.Roles.FindOrAdd(RoleKey).BlueprintPath = ObjPath;
				}
			}
		}

		// Remove any incomplete entries that lack both body and blueprint.
		for (auto It = Cache.Roles.CreateIterator(); It; ++It)
		{
			if (!It.Value().IsValid())
			{
				It.RemoveCurrent();
			}
		}

		// 3. Populate gender/build metadata + harvest shared hair/eyebrow/beard groom pool from built cast roles
		//    so bald cast roles (e.g. trader/merchant) and all 16 CrowdSample characters receive full grooms.
		for (auto& Pair : Cache.Roles)
		{
			FRoleAssets& RoleAssets = Pair.Value;
			InferRoleGenderAndBuild(Pair.Key, RoleAssets, RoleAssets.bIsFemale, RoleAssets.BodyBuild);
			HarvestRoleGroomsIntoPools(RoleAssets, Cache);
		}

		ReadPortraits(Cache);

		// 4. Register any mounted UE 5.8 MetaHuman Crowd Sample characters under /MetaHumanCrowdContent.
		//    Safe no-op (with zero DoesPackageExist warnings) when Plugins/MetaHumanCrowdContent is unmounted.
		if (HasCrowdContentMount())
		{
			for (const FSpaceCrowdPresetSpec& Preset : SpaceMetaHuman::CrowdSamplePresets())
			{
				if (!Preset.RoleKey || !Preset.BodyPath)
				{
					continue;
				}
				const FString BodyObjPath = NormalizeObjectPath(Preset.BodyPath);
				const FString BodyPkg = FPackageName::ObjectPathToPackageName(BodyObjPath);
				if (!SafeDoesPackageExist(BodyPkg))
				{
					continue;
				}
				FRoleAssets CrowdAssets;
				CrowdAssets.BlueprintPath = Preset.BlueprintPath ? FString(Preset.BlueprintPath) : FString();
				CrowdAssets.BodyPath = BodyObjPath;
				CrowdAssets.FacePath = Preset.FacePath ? NormalizeObjectPath(Preset.FacePath) : FString();
				CrowdAssets.BodyBuild = Preset.BodyBuild;
				CrowdAssets.bIsFemale = Preset.bIsFemale;
				CrowdAssets.bIsCrowdSample = true;
				CrowdAssets.bPopulatedFromBP = true;

				const FString Key = FString(Preset.RoleKey).ToLower();
				Cache.Roles.Add(Key, MoveTemp(CrowdAssets));
				// The heavy builds stay out of the crowd: no suit or coat ever sat well on them.
				if (!IsHeavyBuild(Key) && HasFittedOutfit(Key, FPackageName::GetShortName(BodyPkg)))
				{
					Cache.CrowdRoleKeys.AddUnique(Key);
				}
			}
		}
		Cache.CrowdRoleKeys.Sort();
	}

	void EnsureSharedGroomPoolsPopulated()
	{
		ScanCast();
		FCastRegistry& Cache = Registry();
		if (Cache.bSharedGroomPoolsEnsured
			&& !Cache.FemaleHairPool.IsEmpty()
			&& !Cache.MaleHairPool.IsEmpty()
			&& !Cache.EyebrowPool.IsEmpty())
		{
			return;
		}
		Cache.bSharedGroomPoolsEnsured = true;

		// Eagerly populate cast.json / AssetRegistry hero Blueprints once on first miss so CrowdSample
		// characters (which ship without baked hair grooms) NEVER spawn bald even when resolved first.
		for (auto& Pair : Cache.Roles)
		{
			FRoleAssets& RoleAssets = Pair.Value;
			if (RoleAssets.bIsCrowdSample)
			{
				continue;
			}
			if (!RoleAssets.bPopulatedFromBP && !RoleAssets.BlueprintPath.IsEmpty())
			{
				PopulateFromBlueprint(RoleAssets);
			}
			InferRoleGenderAndBuild(Pair.Key, RoleAssets, RoleAssets.bIsFemale, RoleAssets.BodyBuild);
			HarvestRoleGroomsIntoPools(RoleAssets, Cache);
		}

		// Secondary fallback: if cast.json/BP harvesting still left any core groom pool empty, scan
		// /Game/MetaHumans directly via AssetRegistry for UGroomAsset packages on disk.
		if ((Cache.FemaleHairPool.IsEmpty() || Cache.MaleHairPool.IsEmpty() || Cache.EyebrowPool.IsEmpty())
			&& (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry"))
				|| FModuleManager::Get().LoadModule(TEXT("AssetRegistry")) != nullptr))
		{
			IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
			AssetRegistry.ScanPathsSynchronous({FString(MetaHumanRoot)});
			TArray<FAssetData> GroomAssetsFound;
			AssetRegistry.GetAssetsByPath(FName(MetaHumanRoot), GroomAssetsFound, true);
			const FTopLevelAssetPath GroomClassPath = UGroomAsset::StaticClass()->GetClassPathName();
			for (const FAssetData& Data : GroomAssetsFound)
			{
				if (Data.AssetClassPath != GroomClassPath)
				{
					continue;
				}
				const FString ObjPath = Data.GetSoftObjectPath().ToString();
				const FString AssetName = Data.AssetName.ToString();
				const FString LowerCombined = (AssetName + TEXT("_") + ObjPath).ToLower();
				FGroomSpec Spec;
				Spec.Name = AssetName;
				Spec.GroomPath = ObjPath;
				Spec.bUseCards = false;
				// Pair with sibling *_Binding package when present so SourceHeadRef inverse is exact.
				const FString CandidateBinding = Data.PackagePath.ToString() / (AssetName + TEXT("_Binding"));
				if (FPackageName::DoesPackageExist(CandidateBinding))
				{
					Spec.BindingPath = NormalizeObjectPath(CandidateBinding);
				}

				if (IsEyebrowGroom(LowerCombined))
				{
					AddUniqueGroomToPool(Cache.EyebrowPool, Spec);
				}
				else if (IsBeardGroom(LowerCombined))
				{
					AddUniqueGroomToPool(Cache.BeardPool, Spec);
				}
				else if (IsMustacheGroom(LowerCombined))
				{
					AddUniqueGroomToPool(Cache.MustachePool, Spec);
				}
				else if (IsHeadHairGroom(LowerCombined))
				{
					const bool bLooksMale = LowerCombined.Contains(TEXT("dock_master"))
						|| LowerCombined.Contains(TEXT("guard"))
						|| LowerCombined.Contains(TEXT("engineer"))
						|| LowerCombined.Contains(TEXT("colonist"))
						|| LowerCombined.Contains(TEXT("meridian_citizen_a"));
					AddUniqueGroomToPool(bLooksMale ? Cache.MaleHairPool : Cache.FemaleHairPool, Spec);
				}
			}
		}

		UE_LOG(LogSpaceMetaHuman, Display,
			TEXT("[MetaHuman] GroomPools populated: FemaleHair=%d MaleHair=%d Eyebrow=%d Beard=%d Mustache=%d Roles=%d CrowdEligible=%d"),
			Cache.FemaleHairPool.Num(),
			Cache.MaleHairPool.Num(),
			Cache.EyebrowPool.Num(),
			Cache.BeardPool.Num(),
			Cache.MustachePool.Num(),
			Cache.Roles.Num(),
			Cache.CrowdRoleKeys.Num());
	}


	bool GrownUps()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStature"));
		return !bPrior;
	}

	bool BearsArms(const FString& Key)
	{
		for (const TCHAR* Job : {TEXT("guard"), TEXT("raider"), TEXT("lookout"), TEXT("security"), TEXT("troop"), TEXT("marine"), TEXT("watch"), TEXT("gunner"), TEXT("boarder"), TEXT("pirate"), TEXT("outlaw"), TEXT("mercenary"), TEXT("bounty"), TEXT("scout"), TEXT("commander")})
		{
			if (Key.Contains(Job)) { return true; }
		}
		return false;
	}

	/** The smallest build has a soft young face: with a rifle it looked like a child. Somebody taller takes that place; everybody else keeps their own. */
	FRoleAssets* Grown(FRoleAssets* Picked, const FString& Key, const int32 Seed)
	{
		if (!GrownUps() || !Picked || !BearsArms(Key) || !Picked->BodyPath.Contains(TEXT("ShortFemale_"))) { return Picked; }
		static const TCHAR* const Others[] = {TEXT("crowd_average_female_01"), TEXT("crowd_average_female_02"), TEXT("crowd_tall_female_01"), TEXT("crowd_tall_female_02")};
		FRoleAssets* Other = Registry().Roles.Find(Others[MixAppearanceHash(static_cast<uint32>(Seed) ^ 0x51A7E3D1u)%static_cast<uint32>(UE_ARRAY_COUNT(Others))]);
		return Other ? Other : Picked;
	}

	FRoleAssets* PickRole(const FString& Role, const int32 Seed)
	{
		ScanCast();
		FCastRegistry& Cache = Registry();
		if (Cache.Roles.IsEmpty())
		{
			return nullptr;
		}
		// Anyone still written down with a heavy build gets the ordinary one of the same head number.
		const FString Key = Role.ToLower().Replace(TEXT("crowd_heavyset_"), TEXT("crowd_average_"));
		const bool bIsExplicitCrowdPreset = Key.StartsWith(TEXT("crowd_"));

		// The single-body calibration option leaves the player and explicit
		// wardrobe test requests intact.
		const bool bIsPlayerPilotHero = (Seed == 0 && Key == TEXT("pilot"));
		if (SpaceMetaHuman::IsSingleArchetypeNpcModeEnabled() && !bIsPlayerPilotHero && !bIsExplicitCrowdPreset)
		{
			const FString CanonicalKey = FString(SpaceMetaHuman::CanonicalSlimNpcRoleKey()).ToLower();
			if (FRoleAssets* CanonicalSlim = Cache.Roles.Find(CanonicalKey))
			{
				return CanonicalSlim;
			}
			// Graceful fallback if /MetaHumanCrowdContent is unmounted: pick slimmest built m_med_nrw cast role.
			for (const TCHAR* SlimFallback : {TEXT("colonist"), TEXT("engineer"), TEXT("guard")})
			{
				if (FRoleAssets* FoundSlim = Cache.Roles.Find(SlimFallback))
				{
					return FoundSlim;
				}
			}
		}

		// Direct hit: preserve exact hero role when Seed == 0 (e.g. player pilot) or when explicitly requesting
		// a specific CrowdSample preset (`crowd_*`), or when no CrowdSample plugin is mounted.
		if (FRoleAssets* Direct = Cache.Roles.Find(Key))
		{
			if (Seed == 0 || bIsExplicitCrowdPreset || Cache.CrowdRoleKeys.IsEmpty())
			{
				return Direct;
			}
			// For crowd NPCs with Seed != 0, blend the 16 mounted CrowdSample MetaHumans with the hero cast
			// so plazas, markets, and cantinas showcase up to 28 unique faces & 8 distinct body builds!
			const bool bCrowdEligibleRole =
				Key == TEXT("colonist") || Key == TEXT("meridian_citizen_a") || Key == TEXT("trader")
				|| Key == TEXT("merchant") || Key == TEXT("mechanic") || Key == TEXT("engineer")
				|| Key == TEXT("guard") || Key == TEXT("senate_aide") || Key == TEXT("medbay_medic");
			if (!bCrowdEligibleRole)
			{
				return Direct;
			}
			const uint32 Roll = MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Key)) % 100u;
			// Keep the specialist cut and recognizable faces at service desks.
			// The rest of the plaza still draws from the wider crowd pool.
			const bool bSpecialist = Key == TEXT("guard") || Key == TEXT("mechanic") || Key == TEXT("engineer")
				|| Key == TEXT("medbay_medic") || Key == TEXT("trader");
			// Working clothes and the watch's armour are cut for every build now, so a patrol or a dock crew need
			// not share one face, and nor do the infirmaries.
			static const bool bPriorFaces = FParse::Param(FCommandLine::Get(), TEXT("PriorFaces"));
			const FString Line = Key == TEXT("guard") ? TEXT("watch_") : Key == TEXT("medbay_medic") ? TEXT("aid_") : TEXT("hand_");
			const bool bOwnCutOnly = !FPackageName::DoesPackageExist(OrbitalPackage(Line + TEXT("averagefemale")));
			const uint32 Own = bPriorFaces ? (bSpecialist ? 74u : 30u) : bOwnCutOnly ? 74u : 8u;
			if (Roll < Own)
			{
				return Direct;
			}
			// The everyday faces of the cast mix with the crowd's, wherever their build has the clothes for the job.
			TArray<FRoleAssets*, TInlineAllocator<32>> Pool;
			for (const FString& CrowdKey : Cache.CrowdRoleKeys)
			{
				if (FRoleAssets* Found = Cache.Roles.Find(CrowdKey)) { Pool.Add(Found); }
			}
			if (!bPriorFaces)
			{
				static const TCHAR* const Everyday[] = {TEXT("colonist"), TEXT("meridian_citizen_a"), TEXT("trader"),
					TEXT("merchant"), TEXT("mechanic"), TEXT("engineer"), TEXT("dock_master")};
				for (const TCHAR* Name : Everyday)
				{
					FRoleAssets* Found = Cache.Roles.Find(Name);
					if (Found && FPackageName::DoesPackageExist(OrbitalPackage(Line + Name))) { Pool.AddUnique(Found); }
				}
			}
			return Pool.IsEmpty() ? Direct
				: Pool[MixAppearanceHash(static_cast<uint32>(Seed) ^ 0x6C8E9CF5u) % static_cast<uint32>(Pool.Num())];
		}

		// Thematic mappings covering all 14 unbuilt cast.json roles + gameplay role synonyms so
		// every role deterministically resolves to a guaranteed built MetaHuman (0% mannequin fallback).
		// Unbuilt cast.json entries still check their own name first via Cache.Roles.Find(Key) above,
		// so once any role is built in cast.json it automatically takes precedence.
		static const TMap<FString, TArray<FString>> Aliases = {
			// --- Unbuilt cast.json roles mapped to matching built MetaHuman archetypes ---
			{TEXT("flight_controller"), {TEXT("pilot"), TEXT("officer"), TEXT("senate_aide")}},
			{TEXT("cargo_loader"), {TEXT("dock_master"), TEXT("mechanic"), TEXT("engineer")}},
			{TEXT("shuttle_captain"), {TEXT("pilot"), TEXT("officer"), TEXT("dock_master")}},
			{TEXT("marine_trooper"), {TEXT("guard"), TEXT("officer")}},
			{TEXT("citadel_commander"), {TEXT("officer"), TEXT("guard")}},
			{TEXT("recon_scout"), {TEXT("pilot"), TEXT("guard"), TEXT("officer")}},
			{TEXT("miner_foreman"), {TEXT("engineer"), TEXT("mechanic"), TEXT("dock_master")}},
			{TEXT("refinery_tech"), {TEXT("engineer"), TEXT("mechanic")}},
			{TEXT("surveyor"), {TEXT("colonist"), TEXT("engineer"), TEXT("pilot")}},
			{TEXT("meridian_citizen_b"), {TEXT("meridian_citizen_a"), TEXT("senate_aide"), TEXT("merchant")}},
			{TEXT("bartender"), {TEXT("trader"), TEXT("dock_master"), TEXT("merchant")}},
			{TEXT("traveller"), {TEXT("colonist"), TEXT("trader"), TEXT("meridian_citizen_a")}},
			{TEXT("raider"), {TEXT("guard"), TEXT("colonist"), TEXT("dock_master")}},
			{TEXT("smuggler"), {TEXT("trader"), TEXT("colonist"), TEXT("pilot")}},
			// --- Gameplay & crew role synonyms ---
			{TEXT("worker"), {TEXT("engineer"), TEXT("mechanic"), TEXT("dock_master")}},
			{TEXT("hand"), {TEXT("mechanic"), TEXT("engineer"), TEXT("dock_master")}},
			{TEXT("docker"), {TEXT("dock_master"), TEXT("mechanic"), TEXT("engineer")}},
			{TEXT("miner"), {TEXT("engineer"), TEXT("mechanic")}},
			{TEXT("tech"), {TEXT("engineer"), TEXT("mechanic")}},
			{TEXT("farmer"), {TEXT("colonist"), TEXT("trader")}},
			{TEXT("grower"), {TEXT("colonist"), TEXT("trader")}},
			{TEXT("leader"), {TEXT("officer"), TEXT("senate_aide"), TEXT("dock_master")}},
			{TEXT("commander"), {TEXT("officer"), TEXT("guard")}},
			{TEXT("captain"), {TEXT("pilot"), TEXT("officer"), TEXT("dock_master")}},
			{TEXT("security"), {TEXT("guard"), TEXT("officer")}},
			{TEXT("trooper"), {TEXT("guard"), TEXT("officer")}},
			{TEXT("scout"), {TEXT("pilot"), TEXT("guard"), TEXT("officer")}},
			{TEXT("watch"), {TEXT("guard"), TEXT("dock_master")}},
			{TEXT("gunner"), {TEXT("guard"), TEXT("pilot")}},
			{TEXT("navigator"), {TEXT("officer"), TEXT("pilot")}},
			{TEXT("crew"), {TEXT("pilot"), TEXT("engineer"), TEXT("mechanic"), TEXT("officer")}},
			{TEXT("boarder"), {TEXT("raider"), TEXT("guard"), TEXT("colonist")}},
			{TEXT("barkeep"), {TEXT("bartender"), TEXT("trader"), TEXT("dock_master"), TEXT("merchant")}},
			{TEXT("pirate"), {TEXT("raider"), TEXT("guard"), TEXT("colonist"), TEXT("dock_master")}},
			{TEXT("shopkeeper"), {TEXT("merchant"), TEXT("trader")}},
			{TEXT("vendor"), {TEXT("trader"), TEXT("merchant"), TEXT("colonist")}},
			{TEXT("patron"), {TEXT("meridian_citizen_a"), TEXT("colonist"), TEXT("trader"), TEXT("senate_aide"), TEXT("merchant")}},
			{TEXT("civilian"), {TEXT("meridian_citizen_a"), TEXT("senate_aide"), TEXT("colonist"), TEXT("merchant"), TEXT("trader"), TEXT("medbay_medic")}},
			{TEXT("citizen"), {TEXT("meridian_citizen_a"), TEXT("meridian_citizen_b"), TEXT("senate_aide"), TEXT("colonist"), TEXT("trader"), TEXT("merchant")}},
			{TEXT("scientist"), {TEXT("medbay_medic"), TEXT("senate_aide"), TEXT("engineer")}},
			{TEXT("medic"), {TEXT("medbay_medic"), TEXT("officer")}},
			// --- Expanded Port Meridian, Mos Karran, Outpost & Ship Crew crowd aliases ---
			{TEXT("concord_guard"), {TEXT("guard"), TEXT("officer")}},
			{TEXT("gate_guard"), {TEXT("guard"), TEXT("officer")}},
			{TEXT("starport_pilot"), {TEXT("pilot"), TEXT("officer"), TEXT("dock_master")}},
			{TEXT("deck_crew"), {TEXT("mechanic"), TEXT("engineer"), TEXT("dock_master"), TEXT("pilot")}},
			{TEXT("chief_engineer"), {TEXT("engineer"), TEXT("mechanic"), TEXT("dock_master")}},
			{TEXT("commuter"), {TEXT("meridian_citizen_a"), TEXT("senate_aide"), TEXT("merchant"), TEXT("colonist"), TEXT("trader"), TEXT("medbay_medic")}},
			{TEXT("cafe_patron"), {TEXT("meridian_citizen_a"), TEXT("senate_aide"), TEXT("trader"), TEXT("merchant"), TEXT("pilot")}},
			{TEXT("lounge_guest"), {TEXT("senate_aide"), TEXT("merchant"), TEXT("meridian_citizen_a"), TEXT("officer")}},
			{TEXT("desert_local"), {TEXT("colonist"), TEXT("trader"), TEXT("dock_master"), TEXT("mechanic"), TEXT("merchant")}},
			{TEXT("mos_karran_local"), {TEXT("colonist"), TEXT("trader"), TEXT("dock_master"), TEXT("mechanic"), TEXT("merchant")}},
			{TEXT("nomad"), {TEXT("colonist"), TEXT("trader"), TEXT("dock_master")}},
			{TEXT("bazaar_vendor"), {TEXT("trader"), TEXT("merchant"), TEXT("colonist"), TEXT("dock_master")}},
			{TEXT("dignitary"), {TEXT("senate_aide"), TEXT("merchant"), TEXT("officer"), TEXT("meridian_citizen_a")}},
			{TEXT("noble"), {TEXT("senate_aide"), TEXT("merchant"), TEXT("meridian_citizen_a")}},
			{TEXT("executive"), {TEXT("senate_aide"), TEXT("officer"), TEXT("merchant")}},
			{TEXT("senator"), {TEXT("senate_aide"), TEXT("merchant"), TEXT("officer")}},
			{TEXT("outlaw"), {TEXT("guard"), TEXT("colonist"), TEXT("dock_master"), TEXT("trader")}},
			{TEXT("mercenary"), {TEXT("guard"), TEXT("officer"), TEXT("colonist"), TEXT("dock_master")}},
			{TEXT("smuggler_lookout"), {TEXT("colonist"), TEXT("trader"), TEXT("guard")}},
			{TEXT("bounty_hunter"), {TEXT("guard"), TEXT("officer"), TEXT("pilot")}},
		};
		if (const TArray<FString>* Candidates = Aliases.Find(Key))
		{
			TArray<FRoleAssets*> ValidCandidates;
			for (const FString& Alias : *Candidates)
			{
				if (FRoleAssets* Found = Cache.Roles.Find(Alias))
				{
					ValidCandidates.Add(Found);
				}
			}
			// When /MetaHumanCrowdContent is mounted and Seed != 0, include all 16 CrowdSample characters in the
			// candidate pool for generic crowd/city/outpost roles so dense scenes never repeat identical twins.
			if (Seed != 0 && !Cache.CrowdRoleKeys.IsEmpty())
			{
				for (const FString& CrowdKey : Cache.CrowdRoleKeys)
				{
					if (FRoleAssets* CrowdFound = Cache.Roles.Find(CrowdKey))
					{
						ValidCandidates.AddUnique(CrowdFound);
					}
				}
			}
			if (!ValidCandidates.IsEmpty())
			{
				const uint32 Pick = MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Key))
					% static_cast<uint32>(ValidCandidates.Num());
				return ValidCandidates[Pick];
			}
		}

		// Deterministic fallback across sorted built roles so no NPC ever falls back to a legacy mannequin.
		TArray<FString> BuiltKeys;
		Cache.Roles.GetKeys(BuiltKeys);
		BuiltKeys.Sort();
		if (!BuiltKeys.IsEmpty())
		{
			const uint32 Pick = (GetTypeHash(Key) ^ static_cast<uint32>(Seed)) % static_cast<uint32>(BuiltKeys.Num());
			return Cache.Roles.Find(BuiltKeys[Pick]);
		}
		return nullptr;
	}

	/** Everybody comes through here, near and far. Two builds are never used whichever way they were picked: the heavy ones, for which the
	    ordinary build of the same sex and head number stands in (a trade nobody listed drew from every body there is), and the smallest with a weapon. */
	FRoleAssets* ResolveRole(const FString& Role, const int32 Seed)
	{
		FRoleAssets* Picked = PickRole(Role, Seed);
		if (Picked && Picked->BodyPath.Contains(TEXT("Heavyset")))
		{
			const FString Ordinary = FString::Printf(TEXT("crowd_average_%s_%s"), Picked->bIsFemale ? TEXT("female") : TEXT("male"), Picked->BodyPath.Contains(TEXT("_Head02")) ? TEXT("02") : TEXT("01"));
			FRoleAssets* Other = Registry().Roles.Find(Ordinary);
			Picked = Other ? Other : Registry().Roles.Find(TEXT("colonist"));
		}
		return Grown(Picked, Role.ToLower(), Seed);
	}

	// =========================================================================
	// Role-Based Outfit, Palette, Skin & Hair Diversity System
	// =========================================================================

	uint32 MixAppearanceHash(uint32 Value)
	{
		Value += 0x9E3779B9u;
		Value = (Value ^ (Value >> 16)) * 0x85EBCA6Bu;
		Value = (Value ^ (Value >> 13)) * 0xC2B2AE35u;
		return Value ^ (Value >> 16);
	}

	float HashUnit01(const uint32 Seed, const uint32 Lane)
	{
		const uint32 Mixed = MixAppearanceHash(Seed ^ (Lane * 0x27D4EB2Du + 0x165667B1u));
		return static_cast<float>(Mixed >> 8) * (1.0f / 16777216.0f);
	}

	float HashSigned(const uint32 Seed, const uint32 Lane)
	{
		return HashUnit01(Seed, Lane) * 2.0f - 1.0f;
	}

	FLinearColor ClampPbrAlbedo(const FLinearColor& InColor, const float MinCh = 0.025f, const float MaxCh = 0.88f)
	{
		return FLinearColor(
			FMath::Clamp(InColor.R, MinCh, MaxCh),
			FMath::Clamp(InColor.G, MinCh, MaxCh),
			FMath::Clamp(InColor.B, MinCh, MaxCh),
			1.0f);
	}

	FLinearColor JitterPbrColor(
		const FLinearColor& BaseColor,
		const uint32 Seed,
		const uint32 Lane,
		const float HueJitterDeg,
		const float SatJitter,
		const float ValJitter)
	{
		if (Seed == 0u)
		{
			return ClampPbrAlbedo(BaseColor);
		}
		FLinearColor Hsv = BaseColor.LinearRGBToHSV();
		const float HueDelta = HashSigned(Seed, Lane) * HueJitterDeg;
		const float SatDelta = HashSigned(Seed, Lane + 17u) * SatJitter;
		const float ValDelta = HashSigned(Seed, Lane + 37u) * ValJitter;
		Hsv.R = FMath::Fmod(Hsv.R + HueDelta + 360.0f, 360.0f);
		Hsv.G = FMath::Clamp(Hsv.G + SatDelta, 0.04f, 0.86f);
		Hsv.B = FMath::Clamp(Hsv.B + ValDelta, 0.04f, 0.88f);
		return ClampPbrAlbedo(Hsv.HSVToLinearRGB());
	}

	struct FArchetypeSwatch
	{
		FLinearColor Torso;
		FLinearColor Jacket;
		FLinearColor Legs;
		FLinearColor Boots;
		FLinearColor TrimAccent;
		float BaseWear;
		float BaseRoughnessOffset;
		bool bPreferHelmet;
	};

	static constexpr int32 SwatchesPerArchetype = 6;

	const FArchetypeSwatch* GetArchetypeSwatchTable(const ESpaceNpcArchetype Archetype)
	{
		// Artist-calibrated linear-RGB PBR garment palettes (8 archetypes x 6 curated swatches = 48 colorways).
		// Every swatch maintains clear value/chromatic contrast between Torso/Jacket, Legs, and TrimAccent.
		static const FArchetypeSwatch SecurityGuardSwatches[SwatchesPerArchetype] = {
			// Concord Navy / Tactical Slate / Cyan Insignia
			{FLinearColor(0.11f, 0.16f, 0.27f, 1.f), FLinearColor(0.07f, 0.10f, 0.17f, 1.f), FLinearColor(0.05f, 0.07f, 0.11f, 1.f), FLinearColor(0.03f, 0.04f, 0.05f, 1.f), FLinearColor(0.18f, 0.64f, 0.82f, 1.f), 0.14f, -0.03f, true},
			// Arden Defense Charcoal-Titanium / Safety Amber Badge
			{FLinearColor(0.16f, 0.18f, 0.21f, 1.f), FLinearColor(0.09f, 0.10f, 0.12f, 1.f), FLinearColor(0.06f, 0.07f, 0.08f, 1.f), FLinearColor(0.03f, 0.03f, 0.04f, 1.f), FLinearColor(0.80f, 0.50f, 0.12f, 1.f), 0.22f, 0.02f, true},
			// Ballistic Storm-Slate / Silver Piping
			{FLinearColor(0.22f, 0.26f, 0.30f, 1.f), FLinearColor(0.11f, 0.13f, 0.16f, 1.f), FLinearColor(0.07f, 0.08f, 0.10f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.68f, 0.72f, 0.76f, 1.f), 0.16f, -0.02f, true},
			// Garrison Olive-Charcoal / Brass Rank Trim
			{FLinearColor(0.16f, 0.20f, 0.15f, 1.f), FLinearColor(0.09f, 0.11f, 0.09f, 1.f), FLinearColor(0.06f, 0.07f, 0.06f, 1.f), FLinearColor(0.04f, 0.04f, 0.03f, 1.f), FLinearColor(0.72f, 0.56f, 0.22f, 1.f), 0.24f, 0.03f, true},
			// Obsidian-Cobalt Riot Rig / Ice-Blue Trim
			{FLinearColor(0.08f, 0.12f, 0.20f, 1.f), FLinearColor(0.15f, 0.18f, 0.24f, 1.f), FLinearColor(0.05f, 0.06f, 0.09f, 1.f), FLinearColor(0.03f, 0.03f, 0.04f, 1.f), FLinearColor(0.42f, 0.74f, 0.86f, 1.f), 0.18f, -0.01f, true},
			// Citadel Steel-Grey / Crimson Tactical Stripe
			{FLinearColor(0.26f, 0.28f, 0.31f, 1.f), FLinearColor(0.12f, 0.13f, 0.15f, 1.f), FLinearColor(0.07f, 0.08f, 0.09f, 1.f), FLinearColor(0.03f, 0.04f, 0.04f, 1.f), FLinearColor(0.68f, 0.16f, 0.14f, 1.f), 0.20f, 0.01f, true},
		};

		static const FArchetypeSwatch StarportPilotSwatches[SwatchesPerArchetype] = {
			// Flagship Concord Aerospace White-Slate / Flight-Orange Accent
			{FLinearColor(0.62f, 0.65f, 0.69f, 1.f), FLinearColor(0.14f, 0.22f, 0.34f, 1.f), FLinearColor(0.12f, 0.15f, 0.22f, 1.f), FLinearColor(0.05f, 0.06f, 0.08f, 1.f), FLinearColor(0.84f, 0.36f, 0.09f, 1.f), 0.12f, -0.04f, true},
			// International Flight-Orange / Graphite Harness
			{FLinearColor(0.74f, 0.29f, 0.08f, 1.f), FLinearColor(0.14f, 0.16f, 0.19f, 1.f), FLinearColor(0.10f, 0.11f, 0.14f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.76f, 0.78f, 0.80f, 1.f), 0.18f, -0.02f, true},
			// Deep Orbital Navy / Gold Wings Trim
			{FLinearColor(0.10f, 0.17f, 0.30f, 1.f), FLinearColor(0.06f, 0.10f, 0.18f, 1.f), FLinearColor(0.07f, 0.09f, 0.14f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.78f, 0.62f, 0.20f, 1.f), 0.14f, -0.03f, false},
			// Aerospace Teal / Charcoal Flight Jacket / Amber Seam
			{FLinearColor(0.11f, 0.30f, 0.34f, 1.f), FLinearColor(0.12f, 0.14f, 0.16f, 1.f), FLinearColor(0.08f, 0.10f, 0.12f, 1.f), FLinearColor(0.04f, 0.05f, 0.05f, 1.f), FLinearColor(0.82f, 0.56f, 0.14f, 1.f), 0.16f, -0.01f, true},
			// Test-Wing Burgundy-Slate / Silver Piping
			{FLinearColor(0.36f, 0.12f, 0.15f, 1.f), FLinearColor(0.16f, 0.18f, 0.22f, 1.f), FLinearColor(0.09f, 0.10f, 0.12f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.72f, 0.75f, 0.78f, 1.f), 0.18f, -0.02f, false},
			// Frontier Shuttle Sand-Olive / Cyan Telemetry Trim
			{FLinearColor(0.46f, 0.41f, 0.31f, 1.f), FLinearColor(0.18f, 0.22f, 0.16f, 1.f), FLinearColor(0.12f, 0.13f, 0.10f, 1.f), FLinearColor(0.06f, 0.05f, 0.04f, 1.f), FLinearColor(0.22f, 0.68f, 0.76f, 1.f), 0.28f, 0.03f, true},
		};

		static const FArchetypeSwatch MechanicEngineerSwatches[SwatchesPerArchetype] = {
			// Dockyard Charcoal / Safety-Amber Utility Vest
			{FLinearColor(0.16f, 0.17f, 0.19f, 1.f), FLinearColor(0.76f, 0.44f, 0.08f, 1.f), FLinearColor(0.11f, 0.12f, 0.14f, 1.f), FLinearColor(0.06f, 0.05f, 0.04f, 1.f), FLinearColor(0.84f, 0.68f, 0.16f, 1.f), 0.48f, 0.05f, false},
			// Industrial Cobalt Coveralls / Hazard Yellow Harness
			{FLinearColor(0.14f, 0.25f, 0.42f, 1.f), FLinearColor(0.10f, 0.14f, 0.20f, 1.f), FLinearColor(0.11f, 0.18f, 0.30f, 1.f), FLinearColor(0.05f, 0.05f, 0.05f, 1.f), FLinearColor(0.84f, 0.72f, 0.14f, 1.f), 0.42f, 0.04f, false},
			// Refinery Rust-Ochre / Gunmetal Apron
			{FLinearColor(0.52f, 0.24f, 0.12f, 1.f), FLinearColor(0.16f, 0.17f, 0.18f, 1.f), FLinearColor(0.13f, 0.11f, 0.10f, 1.f), FLinearColor(0.06f, 0.05f, 0.04f, 1.f), FLinearColor(0.74f, 0.56f, 0.28f, 1.f), 0.56f, 0.07f, false},
			// Reactor Steel-Blue / Copper-Pipe Trim
			{FLinearColor(0.24f, 0.32f, 0.38f, 1.f), FLinearColor(0.13f, 0.16f, 0.19f, 1.f), FLinearColor(0.10f, 0.12f, 0.14f, 1.f), FLinearColor(0.05f, 0.05f, 0.06f, 1.f), FLinearColor(0.76f, 0.42f, 0.20f, 1.f), 0.40f, 0.03f, false},
			// Hangar Olive-Drab Rig / High-Vis Orange Piping
			{FLinearColor(0.24f, 0.28f, 0.18f, 1.f), FLinearColor(0.14f, 0.16f, 0.12f, 1.f), FLinearColor(0.12f, 0.13f, 0.10f, 1.f), FLinearColor(0.06f, 0.05f, 0.04f, 1.f), FLinearColor(0.84f, 0.38f, 0.10f, 1.f), 0.52f, 0.06f, false},
			// Foundry Slate-Denim / Welder Tan Vest
			{FLinearColor(0.22f, 0.26f, 0.32f, 1.f), FLinearColor(0.48f, 0.36f, 0.22f, 1.f), FLinearColor(0.12f, 0.14f, 0.18f, 1.f), FLinearColor(0.07f, 0.05f, 0.04f, 1.f), FLinearColor(0.78f, 0.62f, 0.26f, 1.f), 0.50f, 0.05f, false},
		};

		static const FArchetypeSwatch MerchantVendorSwatches[SwatchesPerArchetype] = {
			// Spice Saffron / Deep Burgundy Tunic / Gold Clasp
			{FLinearColor(0.70f, 0.48f, 0.14f, 1.f), FLinearColor(0.36f, 0.10f, 0.14f, 1.f), FLinearColor(0.14f, 0.11f, 0.10f, 1.f), FLinearColor(0.08f, 0.05f, 0.04f, 1.f), FLinearColor(0.82f, 0.68f, 0.26f, 1.f), 0.18f, 0.01f, false},
			// Trade Guild Emerald / Espresso Vest / Brass Trim
			{FLinearColor(0.11f, 0.36f, 0.26f, 1.f), FLinearColor(0.22f, 0.15f, 0.10f, 1.f), FLinearColor(0.12f, 0.11f, 0.10f, 1.f), FLinearColor(0.06f, 0.04f, 0.03f, 1.f), FLinearColor(0.76f, 0.60f, 0.24f, 1.f), 0.16f, 0.00f, false},
			// Meridian Indigo / Warm Cream Apron / Copper Trim
			{FLinearColor(0.68f, 0.62f, 0.50f, 1.f), FLinearColor(0.14f, 0.20f, 0.38f, 1.f), FLinearColor(0.10f, 0.12f, 0.18f, 1.f), FLinearColor(0.06f, 0.05f, 0.05f, 1.f), FLinearColor(0.76f, 0.44f, 0.22f, 1.f), 0.14f, -0.01f, false},
			// Bazaar Terracotta / Charcoal Shawl / Ochre Trim
			{FLinearColor(0.58f, 0.25f, 0.16f, 1.f), FLinearColor(0.18f, 0.18f, 0.20f, 1.f), FLinearColor(0.15f, 0.13f, 0.11f, 1.f), FLinearColor(0.08f, 0.06f, 0.05f, 1.f), FLinearColor(0.80f, 0.60f, 0.22f, 1.f), 0.26f, 0.03f, false},
			// Wine Plum / Warm Stone Coat / Champagne Trim
			{FLinearColor(0.38f, 0.16f, 0.28f, 1.f), FLinearColor(0.52f, 0.48f, 0.42f, 1.f), FLinearColor(0.14f, 0.13f, 0.15f, 1.f), FLinearColor(0.07f, 0.06f, 0.06f, 1.f), FLinearColor(0.82f, 0.74f, 0.52f, 1.f), 0.14f, -0.02f, false},
			// Cantina Teal / Roasted Umber / Amber Trim
			{FLinearColor(0.14f, 0.36f, 0.40f, 1.f), FLinearColor(0.28f, 0.18f, 0.12f, 1.f), FLinearColor(0.12f, 0.11f, 0.10f, 1.f), FLinearColor(0.06f, 0.04f, 0.03f, 1.f), FLinearColor(0.82f, 0.58f, 0.20f, 1.f), 0.22f, 0.02f, false},
		};

		static const FArchetypeSwatch CivilianCommuterSwatches[SwatchesPerArchetype] = {
			// Port Meridian Sage / Cream Collar / Navy Trousers
			{FLinearColor(0.66f, 0.64f, 0.56f, 1.f), FLinearColor(0.28f, 0.38f, 0.32f, 1.f), FLinearColor(0.11f, 0.14f, 0.22f, 1.f), FLinearColor(0.06f, 0.05f, 0.05f, 1.f), FLinearColor(0.74f, 0.62f, 0.38f, 1.f), 0.12f, 0.00f, false},
			// Civic Slate-Blue / Warm Camel Coat / Charcoal Slacks
			{FLinearColor(0.24f, 0.34f, 0.46f, 1.f), FLinearColor(0.56f, 0.42f, 0.26f, 1.f), FLinearColor(0.12f, 0.13f, 0.15f, 1.f), FLinearColor(0.07f, 0.05f, 0.04f, 1.f), FLinearColor(0.78f, 0.74f, 0.64f, 1.f), 0.10f, -0.01f, false},
			// Wine Cardigan / Oatmeal Shirt / Graphite Pants
			{FLinearColor(0.64f, 0.58f, 0.50f, 1.f), FLinearColor(0.42f, 0.14f, 0.18f, 1.f), FLinearColor(0.14f, 0.14f, 0.16f, 1.f), FLinearColor(0.06f, 0.05f, 0.05f, 1.f), FLinearColor(0.74f, 0.66f, 0.52f, 1.f), 0.14f, 0.01f, false},
			// Forest Jacket / Warm Sand Knit / Espresso Trousers
			{FLinearColor(0.62f, 0.52f, 0.38f, 1.f), FLinearColor(0.14f, 0.28f, 0.20f, 1.f), FLinearColor(0.18f, 0.14f, 0.11f, 1.f), FLinearColor(0.08f, 0.06f, 0.04f, 1.f), FLinearColor(0.78f, 0.64f, 0.34f, 1.f), 0.16f, 0.01f, false},
			// Muted Teal / Light Stone / Deep Slate
			{FLinearColor(0.60f, 0.62f, 0.64f, 1.f), FLinearColor(0.16f, 0.34f, 0.38f, 1.f), FLinearColor(0.11f, 0.13f, 0.17f, 1.f), FLinearColor(0.05f, 0.06f, 0.07f, 1.f), FLinearColor(0.76f, 0.54f, 0.28f, 1.f), 0.12f, -0.01f, false},
			// Terracotta Over-Shirt / Ash Knit / Indigo Denim
			{FLinearColor(0.54f, 0.52f, 0.50f, 1.f), FLinearColor(0.54f, 0.26f, 0.18f, 1.f), FLinearColor(0.13f, 0.18f, 0.28f, 1.f), FLinearColor(0.07f, 0.06f, 0.05f, 1.f), FLinearColor(0.80f, 0.70f, 0.44f, 1.f), 0.18f, 0.02f, false},
		};

		static const FArchetypeSwatch MosKarranDesertSwatches[SwatchesPerArchetype] = {
			// Sun-Bleached Linen / Canyon Terracotta Wrap / Brass Clasp
			{FLinearColor(0.68f, 0.60f, 0.46f, 1.f), FLinearColor(0.54f, 0.24f, 0.14f, 1.f), FLinearColor(0.28f, 0.22f, 0.16f, 1.f), FLinearColor(0.14f, 0.10f, 0.07f, 1.f), FLinearColor(0.76f, 0.56f, 0.24f, 1.f), 0.58f, 0.06f, false},
			// Nomad Indigo Dye / Sandstone Tunic / Copper Trim
			{FLinearColor(0.62f, 0.50f, 0.34f, 1.f), FLinearColor(0.14f, 0.22f, 0.36f, 1.f), FLinearColor(0.20f, 0.18f, 0.16f, 1.f), FLinearColor(0.12f, 0.09f, 0.06f, 1.f), FLinearColor(0.78f, 0.46f, 0.22f, 1.f), 0.62f, 0.07f, false},
			// Burnt Sienna / Raw Oatmeal Canvas / Ochre Scarf
			{FLinearColor(0.64f, 0.56f, 0.42f, 1.f), FLinearColor(0.46f, 0.20f, 0.12f, 1.f), FLinearColor(0.24f, 0.19f, 0.14f, 1.f), FLinearColor(0.13f, 0.09f, 0.06f, 1.f), FLinearColor(0.80f, 0.58f, 0.20f, 1.f), 0.64f, 0.08f, false},
			// Dusty Sage Scrub / Weathered Umber / Oasis Turquoise Trim
			{FLinearColor(0.42f, 0.46f, 0.36f, 1.f), FLinearColor(0.28f, 0.20f, 0.14f, 1.f), FLinearColor(0.20f, 0.17f, 0.13f, 1.f), FLinearColor(0.12f, 0.09f, 0.07f, 1.f), FLinearColor(0.24f, 0.62f, 0.60f, 1.f), 0.56f, 0.06f, false},
			// Dune Ochre / Canyon Red Mantle / Bronze Trim
			{FLinearColor(0.64f, 0.48f, 0.24f, 1.f), FLinearColor(0.44f, 0.16f, 0.14f, 1.f), FLinearColor(0.22f, 0.18f, 0.14f, 1.f), FLinearColor(0.12f, 0.08f, 0.06f, 1.f), FLinearColor(0.72f, 0.54f, 0.26f, 1.f), 0.66f, 0.08f, false},
			// Alkali Canvas / Slate-Dust Cloak / Sun-Gold Piping
			{FLinearColor(0.70f, 0.64f, 0.52f, 1.f), FLinearColor(0.28f, 0.30f, 0.32f, 1.f), FLinearColor(0.24f, 0.20f, 0.16f, 1.f), FLinearColor(0.14f, 0.10f, 0.08f, 1.f), FLinearColor(0.82f, 0.66f, 0.28f, 1.f), 0.54f, 0.05f, false},
		};

		static const FArchetypeSwatch HighSocietyDignitarySwatches[SwatchesPerArchetype] = {
			// Senatorial Ivory / Obsidian Coat / Brushed Gold Trim
			{FLinearColor(0.76f, 0.72f, 0.64f, 1.f), FLinearColor(0.08f, 0.09f, 0.11f, 1.f), FLinearColor(0.07f, 0.08f, 0.10f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.84f, 0.70f, 0.30f, 1.f), 0.04f, -0.07f, false},
			// Royal Midnight Navy / Platinum Lapel / Slate Trousers
			{FLinearColor(0.70f, 0.72f, 0.76f, 1.f), FLinearColor(0.08f, 0.13f, 0.26f, 1.f), FLinearColor(0.09f, 0.11f, 0.18f, 1.f), FLinearColor(0.04f, 0.04f, 0.06f, 1.f), FLinearColor(0.78f, 0.80f, 0.84f, 1.f), 0.05f, -0.06f, false},
			// Envoy Burgundy / Champagne Silk / Charcoal Slacks
			{FLinearColor(0.74f, 0.66f, 0.52f, 1.f), FLinearColor(0.32f, 0.08f, 0.12f, 1.f), FLinearColor(0.10f, 0.10f, 0.12f, 1.f), FLinearColor(0.05f, 0.04f, 0.04f, 1.f), FLinearColor(0.82f, 0.72f, 0.38f, 1.f), 0.06f, -0.06f, false},
			// Pearl-Cream / Imperial Emerald / Antique Brass
			{FLinearColor(0.76f, 0.74f, 0.68f, 1.f), FLinearColor(0.08f, 0.26f, 0.20f, 1.f), FLinearColor(0.10f, 0.13f, 0.12f, 1.f), FLinearColor(0.05f, 0.05f, 0.05f, 1.f), FLinearColor(0.80f, 0.66f, 0.28f, 1.f), 0.04f, -0.07f, false},
			// Sovereign Plum / Silver Brocade / Espresso Slacks
			{FLinearColor(0.68f, 0.66f, 0.70f, 1.f), FLinearColor(0.24f, 0.10f, 0.26f, 1.f), FLinearColor(0.12f, 0.10f, 0.12f, 1.f), FLinearColor(0.05f, 0.04f, 0.05f, 1.f), FLinearColor(0.80f, 0.82f, 0.85f, 1.f), 0.05f, -0.05f, false},
			// Champagne Silk / Deep Teal Mantle / Onyx Boots
			{FLinearColor(0.76f, 0.68f, 0.54f, 1.f), FLinearColor(0.09f, 0.26f, 0.30f, 1.f), FLinearColor(0.09f, 0.12f, 0.14f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.84f, 0.72f, 0.34f, 1.f), 0.06f, -0.06f, false},
		};

		static const FArchetypeSwatch OutlawMercenarySwatches[SwatchesPerArchetype] = {
			// Scavenged Oxblood / Soot Charcoal / Rust Buckle
			{FLinearColor(0.36f, 0.11f, 0.10f, 1.f), FLinearColor(0.11f, 0.11f, 0.12f, 1.f), FLinearColor(0.08f, 0.08f, 0.09f, 1.f), FLinearColor(0.05f, 0.04f, 0.04f, 1.f), FLinearColor(0.72f, 0.36f, 0.14f, 1.f), 0.68f, 0.07f, false},
			// Oil-Stained Olive / Matte Black / Amber Visor Trim
			{FLinearColor(0.20f, 0.24f, 0.14f, 1.f), FLinearColor(0.08f, 0.09f, 0.08f, 1.f), FLinearColor(0.09f, 0.10f, 0.08f, 1.f), FLinearColor(0.04f, 0.04f, 0.04f, 1.f), FLinearColor(0.80f, 0.52f, 0.14f, 1.f), 0.62f, 0.06f, true},
			// Scorched Umber Leather / Gunmetal Plates / Copper Studs
			{FLinearColor(0.28f, 0.18f, 0.12f, 1.f), FLinearColor(0.15f, 0.16f, 0.18f, 1.f), FLinearColor(0.12f, 0.10f, 0.09f, 1.f), FLinearColor(0.06f, 0.05f, 0.04f, 1.f), FLinearColor(0.74f, 0.44f, 0.20f, 1.f), 0.72f, 0.08f, false},
			// Faded Crimson Raider / Slate Carapace / Steel Trim
			{FLinearColor(0.46f, 0.14f, 0.14f, 1.f), FLinearColor(0.18f, 0.20f, 0.22f, 1.f), FLinearColor(0.10f, 0.10f, 0.12f, 1.f), FLinearColor(0.05f, 0.05f, 0.05f, 1.f), FLinearColor(0.68f, 0.70f, 0.74f, 1.f), 0.64f, 0.06f, true},
			// Frontier Scrap-Sand / Espresso Duster / Orange Patch
			{FLinearColor(0.46f, 0.38f, 0.26f, 1.f), FLinearColor(0.20f, 0.14f, 0.10f, 1.f), FLinearColor(0.14f, 0.12f, 0.10f, 1.f), FLinearColor(0.07f, 0.05f, 0.04f, 1.f), FLinearColor(0.82f, 0.40f, 0.12f, 1.f), 0.76f, 0.09f, false},
			// Midnight Smoke / Iron Mesh / Blood-Crimson Trim
			{FLinearColor(0.14f, 0.15f, 0.18f, 1.f), FLinearColor(0.07f, 0.08f, 0.10f, 1.f), FLinearColor(0.08f, 0.09f, 0.11f, 1.f), FLinearColor(0.04f, 0.04f, 0.05f, 1.f), FLinearColor(0.72f, 0.16f, 0.16f, 1.f), 0.58f, 0.05f, true},
		};

		switch (Archetype)
		{
		case ESpaceNpcArchetype::SecurityConcordGuard: return SecurityGuardSwatches;
		case ESpaceNpcArchetype::StarportPilot:        return StarportPilotSwatches;
		case ESpaceNpcArchetype::MechanicEngineer:     return MechanicEngineerSwatches;
		case ESpaceNpcArchetype::MerchantVendor:       return MerchantVendorSwatches;
		case ESpaceNpcArchetype::MosKarranDesertLocal: return MosKarranDesertSwatches;
		case ESpaceNpcArchetype::HighSocietyDignitary: return HighSocietyDignitarySwatches;
		case ESpaceNpcArchetype::OutlawMercenary:      return OutlawMercenarySwatches;
		case ESpaceNpcArchetype::CivilianCommuter:
		default:                                       return CivilianCommuterSwatches;
		}
	}

	struct FHairTonePreset
	{
		FLinearColor Tint;
		float Melanin;
		float Redness;
		float Roughness;
		float GreyAmount;
	};

	const FHairTonePreset& PickHairPreset(const uint32 Seed)
	{
		static const FHairTonePreset Presets[] = {
			{FLinearColor(0.05f, 0.04f, 0.04f, 1.f), 0.90f, 0.06f, 0.34f, 0.00f}, // Jet Black
			{FLinearColor(0.12f, 0.08f, 0.06f, 1.f), 0.76f, 0.14f, 0.36f, 0.00f}, // Deep Espresso
			{FLinearColor(0.24f, 0.15f, 0.10f, 1.f), 0.58f, 0.28f, 0.38f, 0.00f}, // Warm Chestnut
			{FLinearColor(0.36f, 0.16f, 0.09f, 1.f), 0.44f, 0.68f, 0.36f, 0.00f}, // Natural Auburn
			{FLinearColor(0.48f, 0.36f, 0.22f, 1.f), 0.26f, 0.22f, 0.40f, 0.00f}, // Honey Blonde
			{FLinearColor(0.28f, 0.23f, 0.18f, 1.f), 0.46f, 0.10f, 0.42f, 0.05f}, // Ash Brown
			{FLinearColor(0.30f, 0.29f, 0.28f, 1.f), 0.52f, 0.06f, 0.46f, 0.42f}, // Salt & Pepper
			{FLinearColor(0.56f, 0.55f, 0.54f, 1.f), 0.16f, 0.04f, 0.48f, 0.78f}, // Silver Grey
		};
		const uint32 Idx = MixAppearanceHash(Seed ^ 0x51A7BEEFu) % static_cast<uint32>(UE_ARRAY_COUNT(Presets));
		return Presets[Idx];
	}

	enum class EGarmentSlotZone : uint8
	{
		SkipOcularOrOral = 0,
		Skin,
		Hair,
		Boots,
		Legs,
		TrimAccent,
		Jacket,
		Torso,
	};

	EGarmentSlotZone ClassifyMaterialSlot(
		const FString& LowerSlotName,
		const FString& LowerMatName,
		const bool bIsFaceComp,
		const bool bIsGroomOrHairComp,
		const bool bIsGarmentComp,
		const int32 SlotIndex)
	{
		const FString Combined = LowerSlotName + TEXT(" ") + LowerMatName;

		// ("Eyebrow" holds "eye": the brows were left out with the eyeballs, so they never took the colour of the
		// hair and kept the thirty per cent of white hairs their material starts with.)
		static const bool bPriorBrows = FParse::Param(FCommandLine::Get(), TEXT("PriorBrows"));
		if (!bPriorBrows && Combined.Contains(TEXT("brow")) && !Combined.Contains(TEXT("brown")))
		{
			return EGarmentSlotZone::Hair;
		}
		if (Combined.Contains(TEXT("eye")) || Combined.Contains(TEXT("cornea")) || Combined.Contains(TEXT("sclera"))
			|| Combined.Contains(TEXT("teeth")) || Combined.Contains(TEXT("saliva")) || Combined.Contains(TEXT("lacrimal"))
			|| Combined.Contains(TEXT("lash")) || Combined.Contains(TEXT("occlusion")) || Combined.Contains(TEXT("caruncle"))
			|| Combined.Contains(TEXT("tongue")) || Combined.Contains(TEXT("gums")) || Combined.Contains(TEXT("nail")))
		{
			return EGarmentSlotZone::SkipOcularOrOral;
		}
		if (bIsGroomOrHairComp || IsHairName(Combined))
		{
			return EGarmentSlotZone::Hair;
		}
		if (bIsFaceComp)
		{
			return EGarmentSlotZone::Skin;
		}
		if (!bIsGarmentComp && (Combined.Contains(TEXT("skin")) || Combined.Contains(TEXT("head"))
			|| Combined.Contains(TEXT("face")) || Combined.Contains(TEXT("body")) || Combined.Contains(TEXT("hand"))
			|| Combined.Contains(TEXT("neck"))))
		{
			return EGarmentSlotZone::Skin;
		}
		if (Combined.Contains(TEXT("boot")) || Combined.Contains(TEXT("shoe")) || Combined.Contains(TEXT("footwear"))
			|| Combined.Contains(TEXT("sole")) || Combined.Contains(TEXT("greave")) || Combined.Contains(TEXT("foot")))
		{
			return EGarmentSlotZone::Boots;
		}
		if (Combined.Contains(TEXT("leg")) || Combined.Contains(TEXT("pant")) || Combined.Contains(TEXT("trouser"))
			|| Combined.Contains(TEXT("bottom")) || Combined.Contains(TEXT("lower")) || Combined.Contains(TEXT("jean"))
			|| Combined.Contains(TEXT("thigh")) || Combined.Contains(TEXT("skirt")))
		{
			return EGarmentSlotZone::Legs;
		}
		if (Combined.Contains(TEXT("trim")) || Combined.Contains(TEXT("accent")) || Combined.Contains(TEXT("stripe"))
			|| Combined.Contains(TEXT("piping")) || Combined.Contains(TEXT("badge")) || Combined.Contains(TEXT("insignia"))
			|| Combined.Contains(TEXT("patch")) || Combined.Contains(TEXT("belt")) || Combined.Contains(TEXT("strap"))
			|| Combined.Contains(TEXT("buckle")) || Combined.Contains(TEXT("harness")) || Combined.Contains(TEXT("collar"))
			|| Combined.Contains(TEXT("cuff")) || Combined.Contains(TEXT("webbing")) || Combined.Contains(TEXT("emblem"))
			|| Combined.Contains(TEXT("button")) || Combined.Contains(TEXT("zipper")) || Combined.Contains(TEXT("visor")))
		{
			return EGarmentSlotZone::TrimAccent;
		}
		if (Combined.Contains(TEXT("jacket")) || Combined.Contains(TEXT("coat")) || Combined.Contains(TEXT("vest"))
			|| Combined.Contains(TEXT("outer")) || Combined.Contains(TEXT("hoodie")) || Combined.Contains(TEXT("armor"))
			|| Combined.Contains(TEXT("carapace")) || Combined.Contains(TEXT("pauldron")) || Combined.Contains(TEXT("chestplate"))
			|| Combined.Contains(TEXT("cloak")) || Combined.Contains(TEXT("poncho")) || Combined.Contains(TEXT("shawl"))
			|| Combined.Contains(TEXT("scarf")) || Combined.Contains(TEXT("tunic")) || Combined.Contains(TEXT("rig")))
		{
			return EGarmentSlotZone::Jacket;
		}
		if (Combined.Contains(TEXT("torso")) || Combined.Contains(TEXT("shirt")) || Combined.Contains(TEXT("top"))
			|| Combined.Contains(TEXT("undersuit")) || Combined.Contains(TEXT("flightsuit")) || Combined.Contains(TEXT("jumpsuit"))
			|| Combined.Contains(TEXT("coverall")) || Combined.Contains(TEXT("sweater")) || Combined.Contains(TEXT("tee")))
		{
			return EGarmentSlotZone::Torso;
		}

		// Deterministic multi-slot fallback for unnamed garment/outfit slots (e.g. UE 5.8 DefaultGarment).
		static const EGarmentSlotZone FallbackCycle[] = {
			EGarmentSlotZone::Torso,
			EGarmentSlotZone::Legs,
			EGarmentSlotZone::Jacket,
			EGarmentSlotZone::Boots,
			EGarmentSlotZone::TrimAccent,
		};
		return FallbackCycle[static_cast<uint32>(FMath::Max(SlotIndex, 0)) % static_cast<uint32>(UE_ARRAY_COUNT(FallbackCycle))];
	}

	bool SetVectorIfParamExists(
		const UMaterialInterface* BaseMat,
		UMaterialInstanceDynamic* DynMat,
		const FName ParamName,
		const FLinearColor& Value)
	{
		FLinearColor Existing = FLinearColor::White;
		if (BaseMat->GetVectorParameterValue(FMaterialParameterInfo(ParamName), Existing))
		{
			DynMat->SetVectorParameterValue(ParamName, Value);
			return true;
		}
		return false;
	}

	bool MultiplyVectorIfParamExists(
		const UMaterialInterface* BaseMat,
		UMaterialInstanceDynamic* DynMat,
		const FName ParamName,
		const FLinearColor& Multiplier,
		const float Most = 1.f)
	{
		FLinearColor Existing = FLinearColor::White;
		if (BaseMat->GetVectorParameterValue(FMaterialParameterInfo(ParamName), Existing))
		{
			const FLinearColor Modulated(
				FMath::Clamp(Existing.R * Multiplier.R, 0.03f, Most),
				FMath::Clamp(Existing.G * Multiplier.G, 0.03f, Most),
				FMath::Clamp(Existing.B * Multiplier.B, 0.03f, Most),
				Existing.A);
			DynMat->SetVectorParameterValue(ParamName, Modulated);
			return true;
		}
		return false;
	}

	bool ScaleScalarIfParamExists(const UMaterialInterface* BaseMat, UMaterialInstanceDynamic* DynMat, const FName ParamName, const float Scale)
	{
		float Existing = 0.f;
		if (!BaseMat->GetScalarParameterValue(FMaterialParameterInfo(ParamName), Existing)) { return false; }
		DynMat->SetScalarParameterValue(ParamName, Existing*Scale);
		return true;
	}

	bool SetScalarIfParamExists(
		const UMaterialInterface* BaseMat,
		UMaterialInstanceDynamic* DynMat,
		const FName ParamName,
		const float Value)
	{
		float Existing = 0.0f;
		if (BaseMat->GetScalarParameterValue(FMaterialParameterInfo(ParamName), Existing))
		{
			DynMat->SetScalarParameterValue(ParamName, Value);
			return true;
		}
		return false;
	}

	bool ShiftScalarIfParamExists(
		const UMaterialInterface* BaseMat,
		UMaterialInstanceDynamic* DynMat,
		const FName ParamName,
		const float Delta,
		const float MinVal,
		const float MaxVal)
	{
		float Existing = 0.0f;
		if (BaseMat->GetScalarParameterValue(FMaterialParameterInfo(ParamName), Existing))
		{
			DynMat->SetScalarParameterValue(ParamName, FMath::Clamp(Existing + Delta, MinVal, MaxVal));
			return true;
		}
		return false;
	}

	// =========================================================================
	// RigLogic Expressive Facial State Machine Helpers
	// =========================================================================

	struct FExpressiveMoodPreset
	{
		float MouthSmile;
		float MouthFrown;
		float BrowRaise;
		float BrowFurrow;
		float EyeCheekRaise;
		float MouthPress;
		float EyeSquintInner;
		float NoseWrinkle;
		float EyeLidPress;
		float JawClench;
		float BaseEyeDroop;
		float BaseJawOpen;
		float BlinkIntervalScale;
		float SaccadeSpeedScale;
	};

	const FExpressiveMoodPreset& GetExpressiveMoodPreset(const ESpaceFacialMood Mood)
	{
		static const FExpressiveMoodPreset Presets[] = {
			// Neutral: calm alert baseline
			{0.06f, 0.00f, 0.04f, 0.00f, 0.05f, 0.00f, 0.05f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 1.00f, 1.00f},
			// RelaxedSmile: soft warm Duchenne smile in cafes, lounges, and plazas
			{0.42f, 0.00f, 0.12f, 0.00f, 0.30f, 0.02f, 0.18f, 0.00f, 0.00f, 0.00f, 0.04f, 0.02f, 0.95f, 0.85f},
			// Cheerful: bright conversational smile / laugh
			{0.80f, 0.00f, 0.32f, 0.00f, 0.58f, 0.04f, 0.36f, 0.06f, 0.00f, 0.00f, 0.00f, 0.06f, 1.05f, 1.10f},
			// FocusedCombat: aiming / combat scowl (brow furrow + intense squint + jaw clench)
			{0.00f, 0.22f, 0.00f, 0.78f, 0.34f, 0.56f, 0.68f, 0.18f, 0.12f, 0.58f, 0.00f, 0.00f, 1.55f, 1.45f},
			// DefensiveAlert: guarded / low-cover vigilance
			{0.00f, 0.30f, 0.08f, 0.46f, 0.18f, 0.36f, 0.30f, 0.08f, 0.06f, 0.28f, 0.00f, 0.00f, 0.85f, 1.30f},
			// AngryHostile: aggressive snarl & furrowed brow
			{0.00f, 0.70f, 0.00f, 0.90f, 0.42f, 0.82f, 0.62f, 0.46f, 0.16f, 0.72f, 0.00f, 0.04f, 0.78f, 1.35f},
			// FatiguedResting: heavy drooping lids, slack jaw & low brow tension when resting/sleeping
			{0.02f, 0.08f, 0.00f, 0.04f, 0.02f, 0.00f, 0.08f, 0.00f, 0.24f, 0.00f, 0.62f, 0.08f, 1.65f, 0.35f},
			// PainFlinch: acute HitReact grimace (tight eye squeeze, nose wrinkle, brow down, jaw clench)
			{0.00f, 0.64f, 0.04f, 0.88f, 0.74f, 0.32f, 0.82f, 0.78f, 0.84f, 0.76f, 0.72f, 0.28f, 0.65f, 0.50f},
		};
		const uint32 Idx = static_cast<uint32>(Mood);
		if (Idx < static_cast<uint32>(UE_ARRAY_COUNT(Presets)))
		{
			return Presets[Idx];
		}
		return Presets[0];
	}

	float EvaluateAsymmetricBlinkEnvelope(const float ElapsedSec, const float DurationSec)
	{
		if (ElapsedSec <= 0.0f || ElapsedSec >= DurationSec || DurationSec <= UE_SMALL_NUMBER)
		{
			return 0.0f;
		}
		const float U = ElapsedSec / DurationSec;
		constexpr float CloseFrac = 0.35f;
		if (U < CloseFrac)
		{
			const float T = U / CloseFrac;
			return 1.0f - (1.0f - T) * (1.0f - T);
		}
		const float T = (U - CloseFrac) / (1.0f - CloseFrac);
		const float Smooth = T * T * (3.0f - 2.0f * T);
		return 1.0f - Smooth;
	}
}

bool SpaceMetaHuman::HasAnyBuilt()
{
	ScanCast();
	return !Registry().Roles.IsEmpty();
}

TArray<FString> SpaceMetaHuman::BuiltRoles()
{
	ScanCast();
	TArray<FString> Out;
	Registry().Roles.GetKeys(Out);
	Out.Sort();
	return Out;
}

bool SpaceMetaHuman::IsSingleArchetypeNpcModeEnabled()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("MultiArchetypeNpcs")))
	{
		return false;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("SingleArchetypeNpcs")))
	{
		return true;
	}
	return CVarNpcSingleArchetype.GetValueOnAnyThread() != 0;
}

const TCHAR* SpaceMetaHuman::CanonicalSlimNpcRoleKey()
{
	return TEXT("crowd_average_male_01");
}

void SpaceMetaHuman::ReloadRegistry()
{
	FCastRegistry& Cache = Registry();
	Cache.bScanned = false;
	Cache.bSharedGroomPoolsEnsured = false;
	Cache.Roles.Reset();
	Cache.PortraitByBody.Reset();
	Cache.CrowdRoleKeys.Reset();
	Cache.FemaleHairPool.Reset();
	Cache.MaleHairPool.Reset();
	Cache.EyebrowPool.Reset();
	Cache.BeardPool.Reset();
	Cache.MustachePool.Reset();
}

bool SpaceMetaHuman::ResolveGroomUseCards(
	const bool bSpecRequestsCards,
	const bool bAssetHasValidCards,
	const EFaceLodTier LodTier,
	const bool bAssetHasUsableStrands)
{
	if (!bAssetHasValidCards)
	{
		return false;
	}
	if (!bAssetHasUsableStrands)
	{
		return true;
	}
	if (LodTier == EFaceLodTier::FarCards)
	{
		return true;
	}
	return bSpecRequestsCards;
}

int32 SpaceMetaHuman::ResolveGroomForcedLod(
	const bool bUseCards,
	const int32 FirstValidCardsLod,
	const EFaceLodTier LodTier)
{
	if (bUseCards && FirstValidCardsLod >= 0)
	{
		return FirstValidCardsLod;
	}
	return (LodTier == EFaceLodTier::FarCards) ? -1 : 0;
}

TArrayView<const FSpaceCrowdPresetSpec> SpaceMetaHuman::CrowdSamplePresets()
{
	// Exact Linux case-sensitive UE 5.8 package paths verified against MetaHumanCrowdSample_5.8.
	// Note: TallFemale_Head01 & TallFemale_Head02 use lowercase `head01`/`head02` inside Body/Face mesh filenames.
	static const FSpaceCrowdPresetSpec Presets[16] = {
		{
			TEXT("crowd_average_female_01"), TEXT("AverageFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head01/BP_AverageFemale_Head01.BP_AverageFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head01/Body/SKM_MHC_AverageFemale_Head01_BodyMesh.SKM_MHC_AverageFemale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head01/Face/SKM_MHC_AverageFemale_Head01_FaceMesh.SKM_MHC_AverageFemale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_average_female_02"), TEXT("AverageFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head02/BP_AverageFemale_Head02.BP_AverageFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head02/Body/SKM_MHC_AverageFemale_Head02_BodyMesh.SKM_MHC_AverageFemale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageFemale_Head02/Face/SKM_MHC_AverageFemale_Head02_FaceMesh.SKM_MHC_AverageFemale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_average_male_01"), TEXT("AverageMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head01/BP_AverageMale_Head01.BP_AverageMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head01/Body/SKM_MHC_AverageMale_Head01_BodyMesh.SKM_MHC_AverageMale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head01/Face/SKM_MHC_AverageMale_Head01_FaceMesh.SKM_MHC_AverageMale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
		{
			TEXT("crowd_average_male_02"), TEXT("AverageMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head02/BP_AverageMale_Head02.BP_AverageMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head02/Body/SKM_MHC_AverageMale_Head02_BodyMesh.SKM_MHC_AverageMale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/AverageMale_Head02/Face/SKM_MHC_AverageMale_Head02_FaceMesh.SKM_MHC_AverageMale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
		{
			TEXT("crowd_heavyset_female_01"), TEXT("HeavysetFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head01/BP_HeavysetFemale_Head01.BP_HeavysetFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head01/Body/SKM_MHC_HeavysetFemale_Head01_BodyMesh.SKM_MHC_HeavysetFemale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head01/Face/SKM_MHC_HeavysetFemale_Head01_FaceMesh.SKM_MHC_HeavysetFemale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumOverweight, true
		},
		{
			TEXT("crowd_heavyset_female_02"), TEXT("HeavysetFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head02/BP_HeavysetFemale_Head02.BP_HeavysetFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head02/Body/SKM_MHC_HeavysetFemale_Head02_BodyMesh.SKM_MHC_HeavysetFemale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetFemale_Head02/Face/SKM_MHC_HeavysetFemale_Head02_FaceMesh.SKM_MHC_HeavysetFemale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumOverweight, true
		},
		{
			TEXT("crowd_heavyset_male_01"), TEXT("HeavysetMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head01/BP_HeavysetMale_Head01.BP_HeavysetMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head01/Body/SKM_MHC_HeavysetMale_Head01_BodyMesh.SKM_MHC_HeavysetMale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head01/Face/SKM_MHC_HeavysetMale_Head01_FaceMesh.SKM_MHC_HeavysetMale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumOverweight, false
		},
		{
			TEXT("crowd_heavyset_male_02"), TEXT("HeavysetMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head02/BP_HeavysetMale_Head02.BP_HeavysetMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head02/Body/SKM_MHC_HeavysetMale_Head02_BodyMesh.SKM_MHC_HeavysetMale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/HeavysetMale_Head02/Face/SKM_MHC_HeavysetMale_Head02_FaceMesh.SKM_MHC_HeavysetMale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumOverweight, false
		},
		{
			TEXT("crowd_short_female_01"), TEXT("ShortFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head01/BP_ShortFemale_Head01.BP_ShortFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head01/Body/SKM_MHC_ShortFemale_Head01_BodyMesh.SKM_MHC_ShortFemale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head01/Face/SKM_MHC_ShortFemale_Head01_FaceMesh.SKM_MHC_ShortFemale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_short_female_02"), TEXT("ShortFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head02/BP_ShortFemale_Head02.BP_ShortFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head02/Body/SKM_MHC_ShortFemale_Head02_BodyMesh.SKM_MHC_ShortFemale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortFemale_Head02/Face/SKM_MHC_ShortFemale_Head02_FaceMesh.SKM_MHC_ShortFemale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_short_male_01"), TEXT("ShortMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head01/BP_ShortMale_Head01.BP_ShortMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head01/Body/SKM_MHC_ShortMale_Head01_BodyMesh.SKM_MHC_ShortMale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head01/Face/SKM_MHC_ShortMale_Head01_FaceMesh.SKM_MHC_ShortMale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
		{
			TEXT("crowd_short_male_02"), TEXT("ShortMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head02/BP_ShortMale_Head02.BP_ShortMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head02/Body/SKM_MHC_ShortMale_Head02_BodyMesh.SKM_MHC_ShortMale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/ShortMale_Head02/Face/SKM_MHC_ShortMale_Head02_FaceMesh.SKM_MHC_ShortMale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
		{
			TEXT("crowd_tall_female_01"), TEXT("TallFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head01/BP_TallFemale_Head01.BP_TallFemale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head01/Body/SKM_MHC_TallFemale_head01_BodyMesh.SKM_MHC_TallFemale_head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head01/Face/SKM_MHC_TallFemale_head01_FaceMesh.SKM_MHC_TallFemale_head01_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_tall_female_02"), TEXT("TallFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head02/BP_TallFemale_Head02.BP_TallFemale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head02/Body/SKM_MHC_TallFemale_head02_BodyMesh.SKM_MHC_TallFemale_head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallFemale_Head02/Face/SKM_MHC_TallFemale_head02_FaceMesh.SKM_MHC_TallFemale_head02_FaceMesh"),
			ESpaceCrowdBodyBuild::FemaleMediumNarrow, true
		},
		{
			TEXT("crowd_tall_male_01"), TEXT("TallMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head01/BP_TallMale_Head01.BP_TallMale_Head01"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head01/Body/SKM_MHC_TallMale_Head01_BodyMesh.SKM_MHC_TallMale_Head01_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head01/Face/SKM_MHC_TallMale_Head01_FaceMesh.SKM_MHC_TallMale_Head01_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
		{
			TEXT("crowd_tall_male_02"), TEXT("TallMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head02/BP_TallMale_Head02.BP_TallMale_Head02"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head02/Body/SKM_MHC_TallMale_Head02_BodyMesh.SKM_MHC_TallMale_Head02_BodyMesh"),
			TEXT("/MetaHumanCrowdContent/Characters/Assembled/TallMale_Head02/Face/SKM_MHC_TallMale_Head02_FaceMesh.SKM_MHC_TallMale_Head02_FaceMesh"),
			ESpaceCrowdBodyBuild::MaleMediumNarrow, false
		},
	};
	return MakeArrayView(Presets);
}

TArrayView<const FSpaceCrowdOutfitPieceSpec> SpaceMetaHuman::CrowdSampleOutfits()
{
	// Exact Linux case-sensitive UE 5.8 ChaosClothAsset (`CA_*`) & colorable `M_Fabric_Crowd` (`MI_crowd_*`) paths
	// verified on disk under Plugins/MetaHumanCrowdContent/Content/Outfits/ (zero dead asset paths).
	// Indexed by ESpaceCrowdBodyBuild: [0]=f_med_nrw, [1]=f_med_ovw, [2]=m_med_nrw, [3]=m_med_ovw.
	static const FSpaceCrowdOutfitPieceSpec Outfits[10] = {
		// --- TOPS (4) ---
		{
			TEXT("OA_Hoodie"), ESpaceCrowdOutfitSlot::Top,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Hoodie/Hoodie/ClothAssets/CA_hoodie_f_med_nrw.CA_hoodie_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Hoodie/Hoodie/ClothAssets/CA_hoodie_f_med_ovw.CA_hoodie_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Hoodie/Hoodie/ClothAssets/CA_hoodie_m_med_nrw.CA_hoodie_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Hoodie/Hoodie/ClothAssets/CA_hoodie_m_med_ovw.CA_hoodie_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Hoodie/Hoodie/Materials/Hoodie/MI_crowd_top_hoodie.MI_crowd_top_hoodie")
		},
		{
			TEXT("OA_Sweater"), ESpaceCrowdOutfitSlot::Top,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Sweater/Sweater/ClothAssets/CA_sweater_f_med_nrw.CA_sweater_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Sweater/Sweater/ClothAssets/CA_sweater_f_med_ovw.CA_sweater_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Sweater/Sweater/ClothAssets/CA_sweater_m_med_nrw.CA_sweater_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Sweater/Sweater/ClothAssets/CA_sweater_m_med_ovw.CA_sweater_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_Sweater/Sweater/Materials/Sweater/MI_crowd_top_sweater.MI_crowd_top_sweater")
		},
		{
			TEXT("OA_TshirtLngSlv"), ESpaceCrowdOutfitSlot::Top,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtLngSlv/TshirtLngSlv/ClothAssets/CA_TshirtLngSlv_f_med_nrw.CA_TshirtLngSlv_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtLngSlv/TshirtLngSlv/ClothAssets/CA_TshirtLngSlv_F_med_ovw.CA_TshirtLngSlv_F_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtLngSlv/TshirtLngSlv/ClothAssets/CA_TshirtLngSlv_m_med_nrw.CA_TshirtLngSlv_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtLngSlv/TshirtLngSlv/ClothAssets/CA_TshirtLngSlv_m_med_ovw.CA_TshirtLngSlv_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtLngSlv/TshirtLngSlv/Materials/Crewneck/MI_crowd_crw.MI_crowd_crw")
		},
		{
			TEXT("OA_TshirtTkPushCufSlv"), ESpaceCrowdOutfitSlot::Top,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtTkPushCufSlv/OA_TshirtTkPushCufSlv/ClothAssets/CA_TshirtTkPushCufSlv_f_med_nrw.CA_TshirtTkPushCufSlv_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtTkPushCufSlv/OA_TshirtTkPushCufSlv/ClothAssets/CA_TshirtTkPushCufSlv_f_med_ovw.CA_TshirtTkPushCufSlv_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtTkPushCufSlv/OA_TshirtTkPushCufSlv/ClothAssets/CA_TshirtTkPushCufSlv_m_med_nrw.CA_TshirtTkPushCufSlv_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtTkPushCufSlv/OA_TshirtTkPushCufSlv/ClothAssets/CA_TshirtTkPushCufSlv_m_med_ovw.CA_TshirtTkPushCufSlv_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Tops/OA_TshirtTkPushCufSlv/OA_TshirtTkPushCufSlv/Materials/MI_crowd_bod01_crewteetk.MI_crowd_bod01_crewteetk")
		},
		// --- BOTTOMS (3) ---
		{
			TEXT("OA_Cargopants"), ESpaceCrowdOutfitSlot::Bottom,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Cargopants/Cargopants/ClothAssets/CA_Cargopants_f_med_nrw.CA_Cargopants_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Cargopants/Cargopants/ClothAssets/CA_Cargopants_f_med_ovw.CA_Cargopants_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Cargopants/Cargopants/ClothAssets/CA_Cargopants_m_med_nrw.CA_Cargopants_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Cargopants/Cargopants/ClothAssets/CA_Cargopants_m_med_ovw.CA_Cargopants_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Cargopants/Cargopants/Materials/Cargopants/MI_crowd_btm_cargopants.MI_crowd_btm_cargopants")
		},
		{
			TEXT("OA_Jeans"), ESpaceCrowdOutfitSlot::Bottom,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans/Jeans/ClothAssets/CA_jeans_f_med_nrw.CA_jeans_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans/Jeans/ClothAssets/CA_jeans_f_med_ovw.CA_jeans_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans/Jeans/ClothAssets/CA_jeans_m_med_nrw.CA_jeans_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans/Jeans/ClothAssets/CA_jeans_m_med_ovw.CA_jeans_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans/Jeans/Materials/Jeans/MI_crowd_btm_jeans_nrm.MI_crowd_btm_jeans_nrm")
		},
		{
			TEXT("OA_Jeans_slm"), ESpaceCrowdOutfitSlot::Bottom,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans_slm/Jeans_slm/ClothAssets/CA_jeans_slm_f_med_nrw.CA_jeans_slm_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans_slm/Jeans_slm/ClothAssets/CA_jeans_slm_f_med_ovw.CA_jeans_slm_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans_slm/Jeans_slm/ClothAssets/CA_jeans_slm_m_med_nrw.CA_jeans_slm_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans_slm/Jeans_slm/ClothAssets/CA_jeans_slm_m_med_ovw.CA_jeans_slm_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Bottoms/OA_Jeans_slm/Jeans_slm/Materials/Jeans_slm/MI_crowd_btm_jeans_slm_custom.MI_crowd_btm_jeans_slm_custom")
		},
		// --- SHOES (3) ---
		{
			TEXT("OA_Boots"), ESpaceCrowdOutfitSlot::Shoes,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Boots/Boots/ClothAssets/CA_Boots_f_med_nrw.CA_Boots_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Boots/Boots/ClothAssets/CA_Boots_f_med_ovw.CA_Boots_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Boots/Boots/ClothAssets/CA_Boots_m_med_nrw.CA_Boots_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Boots/Boots/ClothAssets/CA_Boots_m_med_ovw.CA_Boots_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Boots/Boots/Materials/Boots/MI_crowd_shs_boots.MI_crowd_shs_boots")
		},
		{
			TEXT("OA_CasualSneakers"), ESpaceCrowdOutfitSlot::Shoes,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_CasualSneakers/CasualSneakers/ClothAssets/CA_casualsneakers_f_med_nrw.CA_casualsneakers_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_CasualSneakers/CasualSneakers/ClothAssets/CA_casualsneakers_f_med_ovw.CA_casualsneakers_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_CasualSneakers/CasualSneakers/ClothAssets/CA_casualsneakers_m_med_nrw.CA_casualsneakers_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_CasualSneakers/CasualSneakers/ClothAssets/CA_casualsneakers_m_med_ovw.CA_casualsneakers_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_CasualSneakers/CasualSneakers/Materials/CasualSneakers/MI_crowd_shs_casualsneakers.MI_crowd_shs_casualsneakers")
		},
		{
			TEXT("OA_Hightop"), ESpaceCrowdOutfitSlot::Shoes,
			{
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Hightop/Hightop/ClothAssets/CA_hightop_f_med_nrw.CA_hightop_f_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Hightop/Hightop/ClothAssets/CA_hightop_f_med_ovw.CA_hightop_f_med_ovw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Hightop/Hightop/ClothAssets/CA_hightop_m_med_nrw.CA_hightop_m_med_nrw"),
				TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Hightop/Hightop/ClothAssets/CA_hightop_m_med_ovw.CA_hightop_m_med_ovw"),
			},
			TEXT("/MetaHumanCrowdContent/Outfits/Shoes/OA_Hightop/Hightop/Materials/Hightops/MI_crowd_shs_hightops.MI_crowd_shs_hightops")
		},
	};
	return MakeArrayView(Outfits);
}

FSpaceCrowdOutfitTriplet SpaceMetaHuman::ResolveCrowdOutfitTriplet(
	const ESpaceNpcArchetype Archetype,
	const ESpaceCrowdBodyBuild BodyBuild,
	const int32 Seed,
	const bool bRequirePackagesOnDisk)
{
	FSpaceCrowdOutfitTriplet Out;
	if (bRequirePackagesOnDisk && !HasCrowdContentMount())
	{
		return Out;
	}
	const int32 BuildIdx = FMath::Clamp(
		static_cast<int32>(BodyBuild),
		0,
		static_cast<int32>(ESpaceCrowdBodyBuild::Count) - 1);

	const auto FindPieceById = [](const TCHAR* OutfitId) -> const FSpaceCrowdOutfitPieceSpec*
	{
		for (const FSpaceCrowdOutfitPieceSpec& Piece : CrowdSampleOutfits())
		{
			if (Piece.OutfitId && FCString::Stricmp(Piece.OutfitId, OutfitId) == 0)
			{
				return &Piece;
			}
		}
		return nullptr;
	};

	const auto PickForSlot = [&](
		const ESpaceCrowdOutfitSlot Slot,
		const TArray<const TCHAR*>& PreferredIds,
		const uint32 HashSalt,
		FString& OutCloth,
		FString& OutMat)
	{
		TArray<const FSpaceCrowdOutfitPieceSpec*> Candidates;
		const auto TryAdd = [&](const FSpaceCrowdOutfitPieceSpec* Piece)
		{
			if (!Piece || Piece->Slot != Slot || !IsCrowdOutfitPieceAllowed(Piece->OutfitId))
			{
				return;
			}
			const TCHAR* RawPath = Piece->ClothAssetPaths[BuildIdx];
			if (!RawPath || RawPath[0] == TCHAR('\0'))
			{
				return;
			}
			if (bRequirePackagesOnDisk)
			{
				const FString Pkg = FPackageName::ObjectPathToPackageName(NormalizeObjectPath(RawPath));
				if (!SafeDoesPackageExist(Pkg))
				{
					return;
				}
			}
			Candidates.AddUnique(Piece);
		};

		for (const TCHAR* PrefId : PreferredIds)
		{
			TryAdd(FindPieceById(PrefId));
		}
		// Fallback to any harvested piece for this slot if preferred pieces weren't in the active harvest tier.
		if (Candidates.IsEmpty())
		{
			for (const FSpaceCrowdOutfitPieceSpec& Piece : CrowdSampleOutfits())
			{
				TryAdd(&Piece);
			}
		}
		if (Candidates.IsEmpty())
		{
			return;
		}
		const uint32 Pick = MixAppearanceHash(static_cast<uint32>(Seed) ^ HashSalt)
			% static_cast<uint32>(Candidates.Num());
		const FSpaceCrowdOutfitPieceSpec* Chosen = Candidates[Pick];
		OutCloth = Chosen->ClothAssetPaths[BuildIdx];
		if (Chosen->CrowdMaterialPath && Chosen->CrowdMaterialPath[0] != TCHAR('\0'))
		{
			if (!bRequirePackagesOnDisk
				|| SafeDoesPackageExist(FPackageName::ObjectPathToPackageName(NormalizeObjectPath(Chosen->CrowdMaterialPath))))
			{
				OutMat = Chosen->CrowdMaterialPath;
			}
		}
	};

	TArray<const TCHAR*> PrefTops;
	TArray<const TCHAR*> PrefBottoms;
	TArray<const TCHAR*> PrefShoes;
	switch (Archetype)
	{
	case ESpaceNpcArchetype::SecurityConcordGuard:
	case ESpaceNpcArchetype::StarportPilot:
		PrefTops = {TEXT("OA_Hoodie"), TEXT("OA_Sweater")};
		PrefBottoms = {TEXT("OA_Cargopants")};
		PrefShoes = {TEXT("OA_Boots"), TEXT("OA_Hightop")};
		break;
	case ESpaceNpcArchetype::MechanicEngineer:
	case ESpaceNpcArchetype::OutlawMercenary:
		PrefTops = {TEXT("OA_Hoodie"), TEXT("OA_Sweater")};
		PrefBottoms = {TEXT("OA_Cargopants")};
		PrefShoes = {TEXT("OA_Boots"), TEXT("OA_Hightop")};
		break;
	case ESpaceNpcArchetype::HighSocietyDignitary:
		PrefTops = {TEXT("OA_Sweater"), TEXT("OA_Hoodie")};
		PrefBottoms = {TEXT("OA_Cargopants"), TEXT("OA_Jeans")};
		PrefShoes = {TEXT("OA_Boots"), TEXT("OA_CasualSneakers")};
		break;
	case ESpaceNpcArchetype::MosKarranDesertLocal:
		PrefTops = {TEXT("OA_Hoodie"), TEXT("OA_Sweater")};
		PrefBottoms = {TEXT("OA_Cargopants")};
		PrefShoes = {TEXT("OA_Boots"), TEXT("OA_CasualSneakers")};
		break;
	case ESpaceNpcArchetype::MerchantVendor:
		PrefTops = {TEXT("OA_Sweater"), TEXT("OA_Hoodie")};
		PrefBottoms = {TEXT("OA_Cargopants"), TEXT("OA_Jeans")};
		PrefShoes = {TEXT("OA_Boots"), TEXT("OA_CasualSneakers"), TEXT("OA_Hightop")};
		break;
	case ESpaceNpcArchetype::CivilianCommuter:
	default:
		PrefTops = {TEXT("OA_Sweater"), TEXT("OA_Hoodie")};
		PrefBottoms = {TEXT("OA_Cargopants"), TEXT("OA_Jeans")};
		PrefShoes = {TEXT("OA_CasualSneakers"), TEXT("OA_Hightop"), TEXT("OA_Boots")};
		break;
	}

	PickForSlot(ESpaceCrowdOutfitSlot::Top, PrefTops, 0xA11CE101u ^ static_cast<uint32>(Archetype), Out.TopClothPath, Out.TopMaterialPath);
	PickForSlot(ESpaceCrowdOutfitSlot::Bottom, PrefBottoms, 0xB0770402u ^ static_cast<uint32>(Archetype), Out.BottomClothPath, Out.BottomMaterialPath);
	PickForSlot(ESpaceCrowdOutfitSlot::Shoes, PrefShoes, 0x540E5303u ^ static_cast<uint32>(Archetype), Out.ShoesClothPath, Out.ShoesMaterialPath);
	return Out;
}

FName SpaceMetaHuman::HandGripSocket(const USkeletalMeshComponent* BodyMesh)
{
	static const FName CustomGrip(TEXT("HandGrip_R"));
	static const FName FallbackHand(TEXT("hand_r"));
	if (BodyMesh && BodyMesh->DoesSocketExist(CustomGrip))
	{
		return CustomGrip;
	}
	return FallbackHand;
}

FTransform SpaceMetaHuman::CanonicalHandGripInHandR()
{
	// Verified directly from Content/Characters/Mannequins/Meshes/SK_Mannequin.uasset USkeletalMeshSocket HandGrip_R
	// attached to hand_r: -X runs wrist->fingers (-7.012 cm = palm center), +Y enters curled palm (+2.049 cm),
	// +Z points thumb-up, and +90 deg Yaw maps HandGrip_R +Y onto hand_r -X.
	return FTransform(FRotator(0.0, 90.0, 0.0), FVector(-7.012, 2.049, 0.0), FVector::OneVector);
}

FTransform SpaceMetaHuman::CanonicalHandGripInHandL()
{
	// Verified directly from Content/Characters/Mannequins/Meshes/SK_Mannequin.uasset USkeletalMeshSocket HandGrip_L
	// attached to hand_l: +X runs wrist->fingers (+7.521 cm), -Y enters curled palm (-2.529 cm), Yaw +90 / Roll 180.
	return FTransform(FRotator(0.0, 90.0, 180.0), FVector(7.521, -2.529, 0.0), FVector::OneVector);
}

FTransform SpaceMetaHuman::TabletInHandL()
{
	// Palm up under the back of it, the fingers lying across towards the upper right corner. The model's glass
	// is on its -Z side and the top of the picture is on -Y; hand_l has +X along the fingers and -Y out of the palm.
	const double Across = FMath::DegreesToRadians(50.), S = FMath::Sin(Across), C = FMath::Cos(Across);
	const FVector X(-S,0.,-C), Y(-C,0.,S);
	return FTransform(FRotationMatrix::MakeFromXY(X,Y).ToQuat(), FVector(7.6,-4.3,0.) - X*2.6 - Y*2.2);
}

TArrayView<const FSpaceHeldPropMountSpec> SpaceMetaHuman::HeldPropMountCatalog()
{
	// Single-source-of-truth NPC/character weapon & handheld prop mount catalog.
	// All RelativeLocationCm / RelativeRotationDeg values are in the canonical HandGrip_R palm frame
	// (origin = palm hollow, +Y = forward along fingers, +Z = thumb-up, +X = inward toward left hand).
	// Every /Game/... mesh path is verified to exist on disk under Content/ with exact measured GLB bounds.
	static const TArray<FSpaceHeldPropMountSpec> Catalog = []()
	{
		TArray<FSpaceHeldPropMountSpec> Items;
		Items.Reserve(18);

		const auto Add = [&Items](
			const TCHAR* InPropId,
			const TCHAR* InMeshPath,
			const FVector& InLocCm,
			const FRotator& InRotDeg,
			const FVector& InScale,
			const FVector& InLeftForegripLocalCm,
			const FRotator& InLeftForegripLocalRotDeg,
			const FVector& InMuzzleLocalCm,
			const bool bInTwoHanded,
			const TCHAR* InSocket,
			const float InPhysicalMaxDimM)
		{
			FSpaceHeldPropMountSpec Spec;
			Spec.PropId = FName(InPropId);
			Spec.MeshPath = InMeshPath;
			Spec.RelativeLocationCm = InLocCm;
			Spec.RelativeRotationDeg = InRotDeg;
			Spec.RelativeScale = InScale;
			Spec.LeftHandForegripLocalCm = InLeftForegripLocalCm;
			Spec.LeftHandForegripLocalRotDeg = InLeftForegripLocalRotDeg;
			Spec.MuzzleLocalCm = InMuzzleLocalCm;
			Spec.bTwoHanded = bInTwoHanded;
			Spec.AttachBoneOrSocket = FName(InSocket);
			Spec.PhysicalMaxDimM = InPhysicalMaxDimM;
			Items.Add(Spec);
		};

		// --- Weapons (make_weapons.py: +X muzzle, +Z up, origin = firing palm grip center) ---
		// Calibrated directly against Lyra SKM_Manny `weapon_r` and retargeted MetaHuman `MH_MM_Rifle_Idle_ADS` /
		// `MH_MM_Rifle_Idle_Hipfire`: RelRot (-11.57, 88.54, -11.37) cancels MetaHuman hand_r pistol-grip wrist rake/cant
		// so SM_rifle sits dead level (0, 90, 0) in ADS with its buttstock (-27.9, 0, +5.0 cm) seated squarely in the
		// right shoulder pocket. LeftHandForegripLocalCm (25.5, 0.0, 3.8) places the LEFT PALM CENTER squarely on the
		// forward rubber handguard ribs (X=19.6..29.6 cm, >8 cm ahead of the X=8.4..17.2 cm magazine!) with Lyra's exact
		// palm-up handguard cradle rotation (-25.14, 38.41, 123.61) deg.
		Add(TEXT("weapon_rifle"),
			TEXT("/Game/Weapons/Space/SM_rifle.SM_rifle"),
			FVector(0.0, 0.0, 0.0),
			FRotator(-11.57, 88.54, -11.37),
			FVector(1.0, 1.0, 1.0),
			FVector(25.8, 0.0, 6.2),
			FRotator(-25.14, 38.41, 123.61),
			FVector(51.0, 0.0, 10.7),
			true,
			TEXT("HandGrip_R"),
			0.709f);

		// SM_pistol raw UE bounds: 0.232 x 0.034 x 0.169 m; calibrated against MH_MM_Pistol_Idle_ADS / Hipfire
		// with Lyra Weaver support hand orientation (5.47, 22.94, 141.0) deg wrapping right knuckles cleanly.
		Add(TEXT("weapon_pistol"),
			TEXT("/Game/Weapons/Space/SM_pistol.SM_pistol"),
			FVector(0.0, 0.0, 0.0),
			FRotator(-11.5, 86.0, -10.5),
			FVector(1.0, 1.0, 1.0),
			FVector(-0.4, 0.6, -0.8),
			FRotator(5.47, 22.94, 141.0),
			FVector(17.5, 0.0, 8.7),
			true,
			TEXT("HandGrip_R"),
			0.232f);

		// --- Holster / Midpoint Stow Mounts (used at midpoint of weapon unequip/holster transitions) ---
		// weapon_rifle_holstered: back sling on spine_03 (fallback spine_05 -> pelvis) so SM_rifle sits flat across upper back.
		Add(TEXT("weapon_rifle_holstered"),
			TEXT("/Game/Weapons/Space/SM_rifle.SM_rifle"),
			FVector(-12.5, -18.5, 4.0),
			FRotator(-18.0, 10.0, -90.0),
			FVector(1.0, 1.0, 1.0),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector(51.0, 0.0, 10.7),
			false,
			TEXT("spine_03"),
			0.709f);

		// weapon_pistol_holstered: hip holster on thigh_r (fallback pelvis) so SM_pistol rides cleanly on right outer thigh.
		Add(TEXT("weapon_pistol_holstered"),
			TEXT("/Game/Weapons/Space/SM_pistol.SM_pistol"),
			FVector(19.4, -3.8, 12.9),
			FRotator(6.3, -0.6, -81.9),
			FVector(1.0, 1.0, 1.0),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector(17.5, 0.0, 8.7),
			false,
			TEXT("thigh_r"),
			0.232f);

		// --- Two-Handed Carried Cargo Crates (SM_cargo_cases raw UE bounds: X=[-0.522,0.510] 1.032m, Y=[-0.90,0.95] 1.85m, Z=[0,1.16] 1.16m) ---
		// Yaw -90 maps crate +Y span inward along HandGrip_R +X from right palm (y=-90cm) to left palm (y=+95cm).
		// The case occupies local Y -90..95 cm. Put the right palm on
		// that face and turn the left palm inward with both thumbs up.
		const bool bPriorCargo = FParse::Param(FCommandLine::Get(),TEXT("PriorArmSwing"))
			|| FParse::Param(FCommandLine::Get(),TEXT("LegacyShoulders"));
		Add(TEXT("prop_cargo_crate_small"),
			TEXT("/Game/Blocks/SM_cargo_cases.SM_cargo_cases"),
			FVector(20.7, 2.0, -12.0),
			FRotator(0.0, -90.0, 0.0),
			FVector(0.32, 0.23, 0.25),
			FVector(0.0, 95.0, 48.0),
			FRotator(180.0, 0.0, 0.0),
			FVector::ZeroVector,
			true,
			TEXT("HandGrip_R"),
			0.426f);
		if (bPriorCargo)
		{
			Items.Last().RelativeLocationCm.X=17.;
			Items.Last().LeftHandForegripLocalRotDeg=FRotator(0.,180.,0.);
		}

		// prop_cargo_crate: scaled 0.372 x 0.481 x 0.336 m (48.1 cm hand span)
		Add(TEXT("prop_cargo_crate"),
			TEXT("/Game/Blocks/SM_cargo_cases.SM_cargo_cases"),
			FVector(23.4, 2.5, -14.0),
			FRotator(0.0, -90.0, 0.0),
			FVector(0.36, 0.26, 0.29),
			FVector(0.0, 95.0, 48.0),
			FRotator(180.0, 0.0, 0.0),
			FVector::ZeroVector,
			true,
			TEXT("HandGrip_R"),
			0.481f);
		if (bPriorCargo) { Items.Last().LeftHandForegripLocalRotDeg=FRotator(0.,180.,0.); }

		// --- Drink Vessels (upright +Z rim aligned to thumb-up HandGrip_R +Z, gripped at vessel mid-height) ---
		// prop_coffee_cup: SM_bollard (0.296 x 0.296 x 0.90 m, Z=0..0.90) -> 8.3 cm dia x 12.2 cm tall
		Add(TEXT("prop_coffee_cup"),
			TEXT("/Game/Blocks/SM_bollard.SM_bollard"),
			FVector(0.8, 0.5, -5.8),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.28, 0.28, 0.135),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.122f);

		// prop_tea_cup: SM_mk_deck_strobe_bollard (0.424 x 0.424 x 1.031 m, Z=0..1.031) -> 8.5 cm dia x 10.8 cm tall
		Add(TEXT("prop_tea_cup"),
			TEXT("/Game/Art/Modular/MicroKit/SM_mk_deck_strobe_bollard.SM_mk_deck_strobe_bollard"),
			FVector(0.8, 0.5, -5.0),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.20, 0.20, 0.105),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.108f);

		// prop_spice_tea_cup: SM_mk_deck_strobe_bollard -> 8.1 cm dia x 11.9 cm tall spiced tea tumbler
		Add(TEXT("prop_spice_tea_cup"),
			TEXT("/Game/Art/Modular/MicroKit/SM_mk_deck_strobe_bollard.SM_mk_deck_strobe_bollard"),
			FVector(0.8, 0.5, -5.6),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.19, 0.19, 0.115),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.119f);

		// prop_tin_mug: SM_roof_stack (0.665 x 0.665 x 1.05 m, Z=0..1.05) -> 9.6 cm dia x 12.1 cm ribbed metallic mug
		Add(TEXT("prop_tin_mug"),
			TEXT("/Game/Blocks/SM_roof_stack.SM_roof_stack"),
			FVector(1.0, 0.5, -5.8),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.145, 0.145, 0.115),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.121f);

		// prop_cocktail_glass: SM_mkl_bio_specimen_cylinder (1.338 x 1.285 x 2.756 m, Z=0..2.756) -> 8.3 cm dia x 18.7 cm glowing stemmed glass
		Add(TEXT("prop_cocktail_glass"),
			TEXT("/Game/Art/Modular/MicroKitLivingCivic/SM_mkl_bio_specimen_cylinder.SM_mkl_bio_specimen_cylinder"),
			FVector(0.8, 0.5, -8.5),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.062, 0.062, 0.068),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.187f);

		// --- Food & Service Props ---
		// prop_noodle_bowl: SM_mk_column_collar_band (1.14 x 1.012 x 0.72 m, centered Z=-0.36..0.36) -> 18.2 x 16.2 x 9.0 cm bowl
		Add(TEXT("prop_noodle_bowl"),
			TEXT("/Game/Art/Modular/MicroKit/SM_mk_column_collar_band.SM_mk_column_collar_band"),
			FVector(4.5, 4.0, 1.5),
			FRotator(0.0, 0.0, 0.0),
			FVector(0.16, 0.16, 0.125),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.182f);

		// prop_serving_cloth: SM_sc_ext_cargo_tie_hoist_lug_1m (1.00 x 0.80 x 0.199 m, centered X/Y) -> 24.0 x 14.4 x 2.8 cm folded cloth
		Add(TEXT("prop_serving_cloth"),
			TEXT("/Game/Art/Ships/Kits/ExteriorPaneling/SM_sc_ext_cargo_tie_hoist_lug_1m.SM_sc_ext_cargo_tie_hoist_lug_1m"),
			FVector(0.5, 2.0, -1.2),
			FRotator(0.0, 90.0, 0.0),
			FVector(0.24, 0.18, 0.14),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.240f);

		// --- Datapads, Clipboards & Worker Tools ---
		// prop_datapad: SM_lamp_strip (0.40 x 1.60 x 0.125 m, glowing screen on -Z face) -> 18.0 x 25.6 x 2.25 cm lit handheld tablet
		Add(TEXT("prop_datapad"),
			TEXT("/Game/Blocks/SM_lamp_strip.SM_lamp_strip"),
			FVector(4.0, 7.5, 1.5),
			FRotator(18.0, 0.0, 180.0),
			FVector(0.45, 0.16, 0.18),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.256f);

		{
			// The same tablet on the other hand, for someone who reads it and works it with the right.
			const FTransform InGrip = TabletInHandL().GetRelativeTransform(CanonicalHandGripInHandL());
			Add(TEXT("prop_datapad_left"), TEXT("/Game/Blocks/SM_lamp_strip.SM_lamp_strip"), InGrip.GetLocation(), InGrip.Rotator(),
				FVector(0.45, 0.16, 0.18), FVector::ZeroVector, FRotator::ZeroRotator, FVector::ZeroVector, false, TEXT("HandGrip_L"), 0.256f);
		}

		// prop_clipboard: SM_sc_ext_phased_radar_plate_2m (1.994 x 1.294 x 0.245 m, Z=0..0.245) -> 29.9 x 22.0 x 2.0 cm manifest board
		Add(TEXT("prop_clipboard"),
			TEXT("/Game/Art/Ships/Kits/ExteriorPaneling/SM_sc_ext_phased_radar_plate_2m.SM_sc_ext_phased_radar_plate_2m"),
			FVector(4.5, 8.0, 0.5),
			FRotator(20.0, 90.0, 0.0),
			FVector(0.15, 0.17, 0.08),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.299f);

		// prop_wrench_tool: SM_mk_hydraulic_actuator (2.847 x 0.467 x 0.539 m, forged clevis jaw along X) -> 37.0 x 5.1 x 5.9 cm wrench
		Add(TEXT("prop_wrench_tool"),
			TEXT("/Game/Art/Modular/MicroKit/SM_mk_hydraulic_actuator.SM_mk_hydraulic_actuator"),
			FVector(0.0, 6.0, 0.0),
			FRotator(0.0, 90.0, 0.0),
			FVector(0.13, 0.11, 0.11),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.370f);

		// prop_wrench: direct calibrated alias for prop_wrench_tool (37.0 cm engineering spanner)
		Add(TEXT("prop_wrench"),
			TEXT("/Game/Art/Modular/MicroKit/SM_mk_hydraulic_actuator.SM_mk_hydraulic_actuator"),
			FVector(0.0, 6.0, 0.0),
			FRotator(0.0, 90.0, 0.0),
			FVector(0.13, 0.11, 0.11),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.370f);

		// prop_scanner: SM_sc_ext_optical_sensor_blister_1m (1.033 x 0.873 x 0.348 m, Z=0..0.348) -> 22.7 x 14.0 x 8.4 cm handheld optic scanner
		Add(TEXT("prop_scanner"),
			TEXT("/Game/Art/Ships/Kits/ExteriorPaneling/SM_sc_ext_optical_sensor_blister_1m.SM_sc_ext_optical_sensor_blister_1m"),
			FVector(0.5, 5.5, -2.5),
			FRotator(0.0, 90.0, 0.0),
			FVector(0.22, 0.16, 0.24),
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			FVector::ZeroVector,
			false,
			TEXT("HandGrip_R"),
			0.227f);

		// Retain the calibrated primitives on older archives. The new meshes
		// carry their own dimensions and share the original palm pivots.
		if (!FParse::Param(FCommandLine::Get(), TEXT("LegacyHeldProps")))
		{
			struct FServiceItem { const TCHAR* Id; const TCHAR* Asset; float SpanM; };
			static constexpr FServiceItem Models[] = {
				{TEXT("prop_coffee_cup"), TEXT("/Game/Art/Fieldware/SM_field_coffee_cup.SM_field_coffee_cup"), 0.13085f},
				{TEXT("prop_tea_cup"), TEXT("/Game/Art/Fieldware/SM_field_tea_cup.SM_field_tea_cup"), 0.10800f},
				{TEXT("prop_spice_tea_cup"), TEXT("/Game/Art/Fieldware/SM_field_spice_tea_cup.SM_field_spice_tea_cup"), 0.11800f},
				{TEXT("prop_tin_mug"), TEXT("/Game/Art/Fieldware/SM_field_tin_mug.SM_field_tin_mug"), 0.12999f},
				{TEXT("prop_cocktail_glass"), TEXT("/Game/Art/Fieldware/SM_field_cocktail_glass.SM_field_cocktail_glass"), 0.18700f},
				{TEXT("prop_noodle_bowl"), TEXT("/Game/Art/Fieldware/SM_field_noodle_bowl.SM_field_noodle_bowl"), 0.18200f},
				{TEXT("prop_serving_cloth"), TEXT("/Game/Art/Fieldware/SM_field_serving_cloth.SM_field_serving_cloth"), 0.23650f},
				{TEXT("prop_wrench_tool"), TEXT("/Game/Art/Fieldware/SM_field_wrench_tool.SM_field_wrench_tool"), 0.37000f},
				{TEXT("prop_wrench"), TEXT("/Game/Art/Fieldware/SM_field_wrench_tool.SM_field_wrench_tool"), 0.37000f},
				{TEXT("prop_datapad"), TEXT("/Game/Art/Fieldware/SM_field_datapad.SM_field_datapad"), 0.25600f},
				{TEXT("prop_datapad_left"), TEXT("/Game/Art/Fieldware/SM_field_datapad.SM_field_datapad"), 0.25600f},
				{TEXT("prop_clipboard"), TEXT("/Game/Art/Fieldware/SM_field_clipboard.SM_field_clipboard"), 0.29900f},
				{TEXT("prop_scanner"), TEXT("/Game/Art/Fieldware/SM_field_scanner.SM_field_scanner"), 0.22700f},
			};
			int32 Fitted = 0;
			for (const FServiceItem& Model : Models)
			{
				if (FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(FString(Model.Asset))))
				{
					const FName Key(Model.Id);
					if (FSpaceHeldPropMountSpec* Mount = Items.FindByPredicate(
						[Key](const FSpaceHeldPropMountSpec& Entry) { return Entry.PropId == Key; }))
					{
						Mount->MeshPath = Model.Asset;
						Mount->RelativeScale = FVector::OneVector;
						Mount->PhysicalMaxDimM = Model.SpanM;
						++Fitted;
					}
				}
			}
			UE_LOG(LogSpaceMetaHuman, Display, TEXT("[Fieldware] fitted %d of %u hand mounts"), Fitted, static_cast<uint32>(UE_ARRAY_COUNT(Models)));
		}

		return Items;
	}();
	return MakeArrayView(Catalog);
}

bool SpaceMetaHuman::FindHeldPropMountSpec(const FName InHeldPropId, FSpaceHeldPropMountSpec& OutSpec)
{
	if (InHeldPropId == NAME_None)
	{
		return false;
	}
	for (const FSpaceHeldPropMountSpec& Entry : HeldPropMountCatalog())
	{
		if (Entry.PropId == InHeldPropId)
		{
			OutSpec = Entry;
			return true;
		}
	}
	return false;
}

FTransform SpaceMetaHuman::ResolveHeldPropAttachment(
	const USkeletalMeshComponent* BodyMesh,
	const FSpaceHeldPropMountSpec& Spec,
	FName& OutAttachBoneOrSocket)
{
	static const FName SocketGripR(TEXT("HandGrip_R"));
	static const FName BoneHandR(TEXT("hand_r"));
	static const FName SocketGripL(TEXT("HandGrip_L"));
	static const FName BoneHandL(TEXT("hand_l"));
	// Canonical holster sockets for midpoint weapon attachment during holster/unholster transitions:
	//   - weapon_pistol -> thigh_r hip holster (fallback pelvis)
	//   - weapon_rifle  -> spine_03 back sling (fallback spine_05 -> pelvis)
	static const FName BoneThighR(TEXT("thigh_r"));
	static const FName BonePelvis(TEXT("pelvis"));
	static const FName BoneSpine03(TEXT("spine_03"));
	static const FName BoneSpine05(TEXT("spine_05"));

	const FName RequestedSocket = (Spec.AttachBoneOrSocket != NAME_None) ? Spec.AttachBoneOrSocket : SocketGripR;
	const FTransform PropInGrip(Spec.RelativeRotationDeg, Spec.RelativeLocationCm, Spec.RelativeScale);

	const auto ComposeIntoBone = [](const FTransform& InPropLocal, const FTransform& InGripInBone) -> FTransform
	{
		FTransform Out;
		Out.SetLocation(InGripInBone.TransformPosition(InPropLocal.GetLocation()));
		Out.SetRotation((InGripInBone.GetRotation() * InPropLocal.GetRotation()).GetNormalized());
		Out.SetScale3D(InPropLocal.GetScale3D());
		return Out;
	};

	if (RequestedSocket == SocketGripR)
	{
		if (BodyMesh && BodyMesh->DoesSocketExist(SocketGripR))
		{
			OutAttachBoneOrSocket = SocketGripR;
			return PropInGrip;
		}
		OutAttachBoneOrSocket = BoneHandR;
		return ComposeIntoBone(PropInGrip, CanonicalHandGripInHandR());
	}

	if (RequestedSocket == SocketGripL)
	{
		if (BodyMesh && BodyMesh->DoesSocketExist(SocketGripL))
		{
			OutAttachBoneOrSocket = SocketGripL;
			return PropInGrip;
		}
		OutAttachBoneOrSocket = BoneHandL;
		return ComposeIntoBone(PropInGrip, CanonicalHandGripInHandL());
	}

	if (RequestedSocket == BoneThighR || RequestedSocket == BonePelvis)
	{
		if (BodyMesh && BodyMesh->DoesSocketExist(RequestedSocket))
		{
			OutAttachBoneOrSocket = RequestedSocket;
			return PropInGrip;
		}
		if (BodyMesh && BodyMesh->DoesSocketExist(BonePelvis))
		{
			OutAttachBoneOrSocket = BonePelvis;
			return PropInGrip;
		}
		OutAttachBoneOrSocket = RequestedSocket;
		return PropInGrip;
	}

	if (RequestedSocket == BoneSpine03 || RequestedSocket == BoneSpine05)
	{
		if (BodyMesh && BodyMesh->DoesSocketExist(RequestedSocket))
		{
			OutAttachBoneOrSocket = RequestedSocket;
			return PropInGrip;
		}
		if (BodyMesh && BodyMesh->DoesSocketExist(BoneSpine03))
		{
			OutAttachBoneOrSocket = BoneSpine03;
			return PropInGrip;
		}
		if (BodyMesh && BodyMesh->DoesSocketExist(BoneSpine05))
		{
			OutAttachBoneOrSocket = BoneSpine05;
			return PropInGrip;
		}
		if (BodyMesh && BodyMesh->DoesSocketExist(BonePelvis))
		{
			OutAttachBoneOrSocket = BonePelvis;
			return PropInGrip;
		}
		OutAttachBoneOrSocket = BoneSpine03;
		return PropInGrip;
	}

	if (BodyMesh && BodyMesh->DoesSocketExist(RequestedSocket))
	{
		OutAttachBoneOrSocket = RequestedSocket;
		return PropInGrip;
	}
	OutAttachBoneOrSocket = BoneHandR;
	return ComposeIntoBone(PropInGrip, CanonicalHandGripInHandR());
}

struct SpaceMetaHuman::FSeatHair
{
	struct FSaved
	{
		TWeakObjectPtr<UGroomComponent> Groom;
		bool bVisible;
	};
	TArray<FSaved,TInlineAllocator<4>> Saved;
};

void SpaceMetaHuman::SetSeatHair(const TArray<TObjectPtr<USceneComponent>>& Parts, const bool bSeated,
	TSharedPtr<FSeatHair>& State)
{
	// The cooked cornrows lose their bound strands after a round trip
	// through SetUseCards, even when the original LOD is restored within
	// a frame. Leave the binding and its simulation intact. Suppress only
	// the invisible groom proxies during first-person flight, retaining
	// the shadow of the pilot's head and the rest of the body.
	static const bool bPrior = FParse::Param(FCommandLine::Get(),TEXT("PriorPilotHair"));
	if (bPrior || bSeated==State.IsValid()) { return; }
	if (!bSeated)
	{
		for (const auto& Capture : State->Saved)
		{
			if (auto* Groom=Capture.Groom.Get()) { Groom->SetVisibility(Capture.bVisible); }
		}
		UE_LOG(LogSpaceMetaHuman,Display,TEXT("[crew-hair] restored %d"),State->Saved.Num());
		State.Reset();
		return;
	}
	State = MakeShared<FSeatHair>();
	for (const auto& Part : Parts)
	{
		auto* Groom=Cast<UGroomComponent>(Part.Get());
		if (!Groom || !Groom->GroomAsset) { continue; }
		State->Saved.Add({Groom,Groom->GetVisibleFlag()});
		Groom->SetCastHiddenShadow(false);
		Groom->SetVisibility(false);
	}
	UE_LOG(LogSpaceMetaHuman,Display,TEXT("[crew-hair] parked %d"),State->Saved.Num());
}

void SpaceMetaHuman::SetBackUnitDocked(const TArray<TObjectPtr<USceneComponent>>& Parts, const bool bDocked)
{
	for (const auto& Part : Parts)
	{
		auto* Suit = Cast<USkeletalMeshComponent>(Part.Get());
		if (!Suit || !Suit->ComponentHasTag(CustomUniformTag)) { continue; }
		const int32 Slot = Suit->GetMaterialIndex(BackUnitSlot);
		const FSkeletalMeshRenderData* Drawn = Suit->GetSkeletalMeshRenderData();
		if (Slot == INDEX_NONE || !Drawn) { continue; }
		for (int32 Lod = 0; Lod < Drawn->LODRenderData.Num(); ++Lod)
		{
			const auto& Sections = Drawn->LODRenderData[Lod].RenderSections;
			for (int32 Index = 0; Index < Sections.Num(); ++Index)
			{
				if (Sections[Index].MaterialIndex == Slot) { Suit->ShowMaterialSection(Slot, Index, !bDocked, Lod); }
			}
		}
	}
}

void SpaceMetaHuman::SetFirstPersonHeadHidden(TArray<USceneComponent*>& Parts, const bool bHidden)
{
	static const FName Neck01Bone(TEXT("neck_01"));
	for (USceneComponent* Part : Parts)
	{
		if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Part))
		{
			if (Prim->ComponentHasTag(HeadPartTag))
			{
				Prim->SetCastHiddenShadow(true);
				Prim->SetOwnerNoSee(bHidden);
				// Also hide in game so 1P cockpit view stays clean even when PlayerController possesses ASpaceShip!
				Prim->SetHiddenInGame(bHidden, false);
			}
			else if (Prim->ComponentHasTag(ClothedSkinBodyTag))
			{
				if (USkeletalMeshComponent* SkinSkel = Cast<USkeletalMeshComponent>(Prim))
				{
					if (SkinSkel->GetBoneIndex(Neck01Bone) != INDEX_NONE)
					{
						if (bHidden)
						{
							SkinSkel->HideBoneByName(Neck01Bone, PBO_None);
						}
						else
						{
							SkinSkel->UnHideBoneByName(Neck01Bone);
						}
					}
				}
			}
		}
	}
}

void SpaceMetaHuman::SetFirstPersonHeadHidden(TArray<TObjectPtr<USceneComponent>>& Parts, const bool bHidden)
{
	static const FName Neck01Bone(TEXT("neck_01"));
	for (const TObjectPtr<USceneComponent>& Part : Parts)
	{
		if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Part.Get()))
		{
			if (Prim->ComponentHasTag(HeadPartTag))
			{
				// Parked cockpit grooms should have no scene proxy or
				// shadow pass. Keep the hidden scalp and walking head intact.
				Prim->SetCastHiddenShadow(!bHidden || Prim->GetVisibleFlag() || !Prim->IsA<UGroomComponent>());
				Prim->SetOwnerNoSee(bHidden);
				// Also hide in game so 1P cockpit view stays clean even when PlayerController possesses ASpaceShip!
				Prim->SetHiddenInGame(bHidden, false);
			}
			else if (Prim->ComponentHasTag(ClothedSkinBodyTag))
			{
				if (USkeletalMeshComponent* SkinSkel = Cast<USkeletalMeshComponent>(Prim))
				{
					if (SkinSkel->GetBoneIndex(Neck01Bone) != INDEX_NONE)
					{
						if (bHidden)
						{
							SkinSkel->HideBoneByName(Neck01Bone, PBO_None);
						}
						else
						{
							SkinSkel->UnHideBoneByName(Neck01Bone);
						}
					}
				}
			}
		}
	}
}

// The authored scalp on a close crop belongs to its donor head. Only the
// styles with a full transferable cap are candidates on a shared face.
// Drawing uniformly from that set avoids giving the first style after
// a run of exclusions three or four times its share of the population.
static FString TransferredFit(const FRoleAssets* Assets, const FString& GroomPath)
{
	FString Root, Tail;
	if (!Assets || Assets->FacePath.IsEmpty() || !GroomPath.Split(TEXT("/Grooms/"), &Root, &Tail)) { return {}; }
	FString Head = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->FacePath));
	FString Source = FPackageName::GetShortName(Root);
	const FString Groom = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(GroomPath));
	if (!Head.RemoveFromStart(TEXT("SKM_MHC_")) || !Head.RemoveFromEnd(TEXT("_FaceMesh")) || !Source.RemoveFromStart(TEXT("MHC_"))) { return {}; }
	const FString Key = FString::Printf(TEXT("GB_%s_%s_%s"), *Head, *Source, *Groom);
	// (asked for every style of every passer-by)
	static TMap<FString, FString> Known;
	if (const FString* Fit = Known.Find(Key)) { return *Fit; }
	const FString Package = TEXT("/Game/MetaHumans/PopulationFits/") + Key;
	return Known.Add(Key, SafeDoesPackageExist(Package) ? Package + TEXT(".") + Key : FString());
}

/** Loose hair falls to the floor its wearer stands on. The groom solver only knows the world's -Z, which on the far half of
 *  a round world points upwards: long hair stood on end there. */
static void HangHair(UGroomComponent* Groom, const FVector& Up)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorHairGravity"));
	if (bPrior || !Groom || !Groom->GroomAsset) { return; }
	FHairSimulationSettings& Sim = Groom->SimulationSettings;
	if (!Sim.bOverrideSettings)
	{
		// (The override replaces the asset's own stiffness and friction too, so those are carried over.)
		const TArray<FHairGroupsPhysics>& Groups = const_cast<const UGroomAsset*>(Groom->GroomAsset.Get())->GetHairGroupsPhysics();
		if (Groups.IsEmpty()) { return; }
		const FHairMaterialConstraints& Own = Groups[0].MaterialConstraints;
		Sim.MaterialConstraints.BendDamping = Own.BendConstraint.BendDamping;
		Sim.MaterialConstraints.BendStiffness = Own.BendConstraint.BendStiffness;
		Sim.MaterialConstraints.StretchDamping = Own.StretchConstraint.StretchDamping;
		Sim.MaterialConstraints.StretchStiffness = Own.StretchConstraint.StretchStiffness;
		Sim.MaterialConstraints.StaticFriction = Own.CollisionConstraint.StaticFriction;
		Sim.MaterialConstraints.KineticFriction = Own.CollisionConstraint.KineticFriction;
		Sim.MaterialConstraints.StrandsViscosity = Own.CollisionConstraint.StrandsViscosity;
		Sim.MaterialConstraints.CollisionRadius = Own.CollisionConstraint.CollisionRadius;
		Sim.ExternalForces.AirDrag = Groups[0].ExternalForces.AirDrag;
		Sim.ExternalForces.AirVelocity = Groups[0].ExternalForces.AirVelocity;
		Sim.SolverSettings.bEnableSimulation = true;
		Sim.bOverrideSettings = true;
	}
	Sim.ExternalForces.GravityVector = Up * -981.0;
	// The solver works from the root bone and adds that bone's own travel as a force: a sudden stop, a long frame or a ship's
	// deck threw hair across the face. The head's nods and turns still move it.
	static const bool bPriorSway = FParse::Param(FCommandLine::Get(), TEXT("PriorHairSway"));
	if (!bPriorSway)
	{
		Sim.SimulationSetup.LinearVelocityScale = 0.f;
		Sim.SimulationSetup.AngularVelocityScale = 0.f;
	}
}

static bool PriorNearHair()
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorNearHair"));
	return bPrior;
}

// MEN and WOMEN in Tools/unreal/import_hair_styles.py. The cast brings nine styles, of which three fit a stranger's head.
static TConstArrayView<FGroomSpec> MoreCrowns(const bool bFemale)
{
	static const auto Make = [](const std::initializer_list<const TCHAR*> Names)
	{
		TArray<FGroomSpec> Out;
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorHairStyles"));
		for (const TCHAR* Name : Names)
		{
			if (bPrior) { break; }
			FGroomSpec& Piece = Out.AddDefaulted_GetRef();
			Piece.Name = Name;
			Piece.GroomPath = FString::Printf(TEXT("/Game/MetaHumans/MHC_crown/Grooms/%s.%s"), Name, Name);
			// (Single hairs come with the wearer's distance, see UpdateFaceLodAndRigLogic: nobody starts with them.)
			Piece.bUseCards = !PriorNearHair();
		}
		return Out;
	};
	static const TArray<FGroomSpec> Men = Make({TEXT("Hair_S_Casual"), TEXT("Hair_S_Clean"), TEXT("Hair_S_Messy"), TEXT("Hair_S_SlickBack"), TEXT("Hair_S_SweptUp"),
		TEXT("Hair_S_BrushCut"), TEXT("Hair_S_RecedeMessy"), TEXT("Hair_S_SideSweptFringe"), TEXT("Hair_S_AfroFade"), TEXT("Hair_M_TwistedBraids")});
	static const TArray<FGroomSpec> Women = Make({TEXT("Hair_S_Pixie"), TEXT("Hair_S_LowPonytail"), TEXT("Hair_S_Updo"), TEXT("Hair_S_UpdoBuns"), TEXT("Hair_M_BobMessy"),
		TEXT("Hair_M_BobCurly"), TEXT("Hair_M_BobSlick"), TEXT("Hair_L_Straight"), TEXT("Hair_L_AfroCurly"), TEXT("Hair_M_TwistedBraids")});
	return bFemale ? Women : Men;
}

/** The copy of a brow, beard or moustache out of the same import, with its binding to this head; nothing where there is none. */
static bool CrownPiece(const FRoleAssets* Assets, const TCHAR* Style, FGroomSpec& Out)
{
	Out.Name = Style;
	Out.GroomPath = FString::Printf(TEXT("/Game/MetaHumans/MHC_crown/Grooms/%s.%s"), Style, Style);
	Out.BindingPath = TransferredFit(Assets, Out.GroomPath);
	Out.MaterialPaths.Reset();
	Out.bUseCards = true;
	return !Out.BindingPath.IsEmpty();
}

// BROWS_MEN and BROWS_WOMEN there. (The cast's nine pairs went to everybody, a guard's thick ones to women too.)
static bool CrownBrows(const FRoleAssets* Assets, const uint32 Roll, FGroomSpec& Out)
{
	static const TCHAR* Men[] = {TEXT("Eyebrows_M_Natural"), TEXT("Eyebrows_M_Full"), TEXT("Eyebrows_M_Messy"), TEXT("Eyebrows_M_FlatThick"),
		TEXT("Eyebrows_M_Thick"), TEXT("Eyebrows_M_Unruly"), TEXT("Eyebrows_M_Dense"), TEXT("Eyebrows_M_Wide")};
	static const TCHAR* Women[] = {TEXT("Eyebrows_M_Natural"), TEXT("Eyebrows_M_Full"), TEXT("Eyebrows_M_Fine"), TEXT("Eyebrows_M_SlightArch"),
		TEXT("Eyebrows_M_Swept"), TEXT("Eyebrows_M_Shaded"), TEXT("Eyebrows_S_Shaded"), TEXT("Eyebrows_L_Shaded")};
	static_assert(static_cast<uint32>(UE_ARRAY_COUNT(Men)) == static_cast<uint32>(UE_ARRAY_COUNT(Women)));
	constexpr uint32 Count = static_cast<uint32>(UE_ARRAY_COUNT(Men));
	for (uint32 Try = 0; !PriorNearHair() && Try < Count; ++Try)
	{
		if (CrownPiece(Assets, (Assets->bIsFemale ? Women : Men)[(Roll+Try) % Count], Out)) { return true; }
	}
	return false;
}

// BEARDS and MUSTACHES there: the two of one place belong together, stubble to stubble.
static bool CrownBeard(const FRoleAssets* Assets, const uint32 Roll, FGroomSpec& Beard, FGroomSpec& Mustache)
{
	static const TCHAR* Beards[] = {TEXT("Beard_S_Stubble"), TEXT("Beard_M_Stubble"), TEXT("Beard_S_Full"), TEXT("Beard_S_Uneven"), TEXT("Beard_S_Curly"), TEXT("Beard_L_Full")};
	static const TCHAR* Mustaches[] = {TEXT("Mustache_S_Stubble"), TEXT("Mustache_M_Stubble"), TEXT("Mustache_S_Full"), TEXT("Mustache_S_Uneven"), TEXT("Mustache_S_Curly"), TEXT("Mustache_L_Full")};
	constexpr uint32 Count = static_cast<uint32>(UE_ARRAY_COUNT(Beards));
	for (uint32 Try = 0; !PriorNearHair() && Try < Count; ++Try)
	{
		const uint32 Place = (Roll+Try) % Count;
		if (CrownPiece(Assets, Beards[Place], Beard) && CrownPiece(Assets, Mustaches[Place], Mustache)) { return true; }
	}
	return false;
}

/** The cast's own hair came as cards only: its copy with single hairs, where one is fitted to this head. The close-up portraits have theirs. */
static FGroomSpec WithHairs(const FRoleAssets* Assets, const FGroomSpec& Own)
{
	FGroomSpec Copy;
	const FString Style = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Own.GroomPath));
	if (PriorNearHair() || Own.GroomPath.Contains(TEXT("/Portraits/")) || !CrownPiece(Assets, *Style, Copy)) { return Own; }
	Copy.Name = Own.Name;
	return Copy;
}

/** The two merchants' own brows are the thinnest pair, of which cards leave nothing: they get others, like the crowd. */
static bool BarelyThere(const FRoleAssets* Assets, const FGroomSpec& Own)
{
	FGroomSpec Other;
	return Own.GroomPath.Contains(TEXT("FlatThin")) && CrownBrows(Assets, 0, Other);
}

/** Whoever works with machines, patients or a weapon has it short or tied. */
static bool KeepsHairShort(const FString& Role)
{
	for (const TCHAR* Job : {TEXT("guard"), TEXT("pilot"), TEXT("engineer"), TEXT("mechanic"), TEXT("medic"), TEXT("marine"), TEXT("trooper"), TEXT("officer"), TEXT("raider"), TEXT("scout"), TEXT("tech")})
	{
		if (Role.Contains(Job)) { return true; }
	}
	return false;
}

static const FGroomSpec* SharedCrown(const FRoleAssets* Assets, const uint32 GroomSeed, const FString& Role)
{
	const FCastRegistry& Cache = Registry();
	const auto& Primary = Assets->bIsFemale ? Cache.FemaleHairPool : Cache.MaleHairPool;
	const auto& Reserve = Assets->bIsFemale ? Cache.MaleHairPool : Cache.FemaleHairPool;
	TArray<const FGroomSpec*, TInlineAllocator<8>> Styles;
	for (const auto& Piece : Primary.IsEmpty() ? Reserve : Primary)
	{
		const FString& Hair = Piece.GroomPath;
		if (Hair.Contains(TEXT("UpdoBraids")) || Hair.Contains(TEXT("Cornrows"))
			|| Hair.Contains(TEXT("PulledBack"))) { continue; }
		Styles.Add(&Piece);
	}
	const int32 Cast = Styles.Num();
	for (const auto& Piece : MoreCrowns(Assets->bIsFemale))
	{
		if (!TransferredFit(Assets, Piece.GroomPath).IsEmpty()) { Styles.Add(&Piece); }
	}
	if (Styles.Num() > Cast && KeepsHairShort(Role))
	{
		Styles.RemoveAll([](const FGroomSpec* Piece) { return Piece->GroomPath.Contains(TEXT("/Hair_L_")) || Piece->GroomPath.Contains(TEXT("/Hair_M_Bob")) || Piece->GroomPath.Contains(TEXT("/Hair_M_Layered")); });
	}
	if (Styles.IsEmpty()) { return nullptr; }
	Styles.Sort([](const FGroomSpec& L, const FGroomSpec& R) { return L.GroomPath < R.GroomPath; });
	return Styles[GroomSeed % static_cast<uint32>(Styles.Num())];
}

static uint32 CrownId(const FString& Role, const uint32 Seed, const FRoleAssets* Assets)
{
	for (const auto& Groom : Assets->Grooms)
	{
		if (IsHeadHairGroom((Groom.Name + TEXT("_") + Groom.GroomPath).ToLower()))
		{
			return GetTypeHash(Groom.GroomPath);
		}
	}
	const FGroomSpec* Hair = SharedCrown(Assets,MixAppearanceHash(Seed ^ GetTypeHash(Role) ^ 0x4A1B900Du),Role);
	return Hair ? GetTypeHash(Hair->GroomPath) : 0;
}

SpacePortraits::FHead SpacePortraits::Lookup(const FString& Role, uint32 Seed)
{
	if (const auto* Model = ResolveRole(Role, static_cast<int32>(Seed)))
	{
		FString Family = Model->BodyPath;
		if (Model->bIsCrowdSample)
		{
			int32 End;
			if (Family.FindChar(TEXT('.'), End)) { Family.LeftInline(End); }
			Family.ReplaceInline(TEXT("_Head01"), TEXT(""));
			Family.ReplaceInline(TEXT("_Head02"), TEXT(""));
		}
		return {GetTypeHash(Model->BodyPath), GetTypeHash(Family), Model->bIsFemale, CrownId(Role, Seed, Model)};
	}
	return {};
}

bool SpaceMetaHuman::UseUpperVoiceSet(const FString& Role, const int32 Seed)
{
	if (const FRoleAssets* CastMember = ResolveRole(Role, Seed)) { return CastMember->bIsFemale; }
	return (Seed & 1) == 0;
}

#include "SpacePortOptics.inl"

/** Which facial hair a man without his own gets, near and far: below 32 beard and moustache, below 42 a beard, else none. */
static uint32 FacialRoll(const uint32 GroomSeed) { return MixAppearanceHash(GroomSeed ^ 0xB3A4D002u) % 100u; }

// Both preloading and construction must resolve the same actual clothes,
// eyebrows and haircut. Requesting every groom for every passerby can pin
// several hundred MB of unused binding and hair data.
template<class FVisit>
static void VisitSharedGrooms(const FString& Role, int32 Seed, const FRoleAssets* Assets,
	bool bHasHeadHair, bool bHasEyebrows, bool bHasFacialHair, FVisit&& Visit)
{
	const FCastRegistry& Cache = Registry();
	const uint32 GroomSeed = MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Role) ^ 0x4A1B900Du);
	// The same eyebrow cards can sit inside a wider forehead or float
	// off the temples. Each transfer wraps the donor UVs onto the
	// target face and follows its actual deformation during dialogue.
	const auto Fitted = [Assets, &Visit](const FGroomSpec& Donor)
	{
		static const bool bLegacy = FParse::Param(FCommandLine::Get(), TEXT("RigidSharedGrooms"));
		if (const FString Fit = bLegacy ? FString() : TransferredFit(Assets, Donor.GroomPath); !Fit.IsEmpty())
		{
			FGroomSpec Piece = Donor;
			Piece.BindingPath = Fit;
			Visit(Piece);
			return;
		}
		Visit(Donor);
	};
	if (!bHasHeadHair)
	{
		if (const auto* Hair = SharedCrown(Assets, GroomSeed, Role)) { Fitted(*Hair); }
	}
	FGroomSpec Own, OwnMustache;
	if (!bHasEyebrows && CrownBrows(Assets, MixAppearanceHash(GroomSeed ^ 0xE7E84001u), Own)) { Visit(Own); }
	else if (!bHasEyebrows && !Cache.EyebrowPool.IsEmpty())
	{
		const uint32 Brows = static_cast<uint32>(Cache.EyebrowPool.Num());
		uint32 BrowIdx = MixAppearanceHash(GroomSeed ^ 0xE7E84001u) % Brows;
		// (Of the thinnest pair nothing is left on the cards that the crowd wears: those people had no brows.)
		static const bool bPriorBrows = FParse::Param(FCommandLine::Get(), TEXT("PriorBrows"));
		for (uint32 Try = 0; !bPriorBrows && Try < Brows && Cache.EyebrowPool[BrowIdx].GroomPath.Contains(TEXT("FlatThin")); ++Try) { BrowIdx = (BrowIdx+1u) % Brows; }
		Fitted(Cache.EyebrowPool[BrowIdx]);
	}
	if (!Assets->bIsFemale && !bHasFacialHair)
	{
		const uint32 Roll = FacialRoll(GroomSeed);
		if (Roll < 42u && CrownBeard(Assets, MixAppearanceHash(GroomSeed ^ 0xB3A4D003u), Own, OwnMustache))
		{
			Visit(Own);
			if (Roll < 32u) { Visit(OwnMustache); }
			return;
		}
		if (Roll < 42u && !Cache.BeardPool.IsEmpty())
		{
			const uint32 BeardIdx = MixAppearanceHash(GroomSeed ^ 0xB3A4D003u) % static_cast<uint32>(Cache.BeardPool.Num());
			Fitted(Cache.BeardPool[BeardIdx]);
		}
		if (Roll < 32u && !Cache.MustachePool.IsEmpty())
		{
			const uint32 StacheIdx = MixAppearanceHash(GroomSeed ^ 0x57AC4E04u) % static_cast<uint32>(Cache.MustachePool.Num());
			Fitted(Cache.MustachePool[StacheIdx]);
		}
	}
}

static FRoleAssets* RenderModel(const FString& Role, const int32 Seed)
{
	FRoleAssets* Standard = ResolveRole(Role,Seed);
	static const bool bPlayerOnly = FParse::Param(FCommandLine::Get(), TEXT("PilotPortraitOnly"));
	if (Standard && !Standard->bIsCrowdSample && (!bPlayerOnly || (Seed==0 && Role==TEXT("pilot"))))
	{
		if (auto* Hero = Registry().PortraitByBody.Find(Standard->BodyPath)) { return Hero; }
	}
	return Standard;
}

FString SpaceMetaHuman::StreetFigure(const FString& Role, const int32 Seed, const FString& RegionHint)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStreetWear"));
	const FRoleAssets* Assets = bPrior ? nullptr : RenderModel(Role, Seed);
	if (!Assets || Assets->BodyPath.IsEmpty()) { return {}; }
	const FString BodyName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->BodyPath));
	const FString Cut = DutyCut(BodyName, Assets->bIsCrowdSample, Role, RegionHint, Seed);
	if (Cut.IsEmpty()) { return {}; }
	const FString Package = TEXT("/Game/Characters/People/StreetWear/SK_StreetWear_") + Cut;
	// Each of these bodies has two heads: whoever wears the second one has it from afar too.
	static const bool bOneHead = FParse::Param(FCommandLine::Get(), TEXT("PriorFarHeads"));
	if (!bOneHead && Assets->bIsCrowdSample && Assets->FacePath.Contains(TEXT("_Head02"), ESearchCase::IgnoreCase) && SafeDoesPackageExist(Package + TEXT("_head02"))) { return Package + TEXT("_head02"); }
	return SafeDoesPackageExist(Package) ? Package : FString();
}

double SpaceMetaHuman::BodyScale(const FString& Role, const int32 Seed)
{
	const double Step = .94+.03*(static_cast<uint32>(Seed)%4u);
	const FRoleAssets* Assets = GrownUps() ? RenderModel(Role, Seed) : nullptr;
	if (!Assets) { return Step; }
	// Centimetres from the soles to the crown, measured on the bodies (the steps alone made a guard of 1.47 m out of the shortest).
	struct FBody { const TCHAR* Name; double Tall; };
	static const FBody Bodies[] = {
		{TEXT("AverageFemale_"), 165.7}, {TEXT("AverageMale_"), 180.}, {TEXT("ShortFemale_"), 156.3}, {TEXT("ShortMale_"), 165.4}, {TEXT("TallFemale_"), 175.5}, {TEXT("TallMale_"), 193.4},
		{TEXT("HeavysetFemale_"), 161.1}, {TEXT("HeavysetMale_"), 180.3}, {TEXT("MHC_pilot"), 170.7}, {TEXT("MHC_guard"), 178.1}, {TEXT("MHC_dock_master"), 184.7}, {TEXT("MHC_engineer"), 180.1},
		{TEXT("MHC_colonist"), 188.5}, {TEXT("MHC_medbay_medic"), 157.2}, {TEXT("MHC_merchant"), 157.5}, {TEXT("MHC_trader"), 180.3}, {TEXT("MHC_meridian_citizen_a"), 184.1}, {TEXT("MHC_officer"), 168.5},
		{TEXT("MHC_senate_aide"), 177.8}, {TEXT("MHC_mechanic"), 172.7}};
	const FBody* Body = Algo::FindByPredicate(Bodies, [Assets](const FBody& It) { return Assets->BodyPath.Contains(It.Name); });
	if (!Body) { return Step; }
	const double Least = (Assets->bIsFemale ? 160. : 165.)+(BearsArms(Role.ToLower()) ? 6. : 0.), Tall = Body->Tall*Step;
	return (Tall < Least ? Least+1.2*(static_cast<uint32>(Seed)%4u) : FMath::Min(Tall, 197.))/Body->Tall;
}

FString SpaceMetaHuman::HeadOf(const FString& Role, const int32 Seed)
{
	const FRoleAssets* Assets = RenderModel(Role, Seed);
	return Assets ? Assets->FacePath : FString();
}

FString SpaceMetaHuman::HairOf(const FString& Role, const int32 Seed)
{
	const FRoleAssets* Assets = RenderModel(Role, Seed);
	if (!Assets) { return {}; }
	const FString BodyName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->BodyPath));
	if (!SpaceHeadwear::Pick(DutyCut(BodyName, Assets->bIsCrowdSample, Role, FString(), Seed), Role, FString(), Seed).IsEmpty()) { return {}; }
	for (const auto& Groom : Assets->Grooms)
	{
		if (IsHeadHairGroom((Groom.Name + TEXT("_") + Groom.GroomPath).ToLower())) { return Groom.GroomPath; }
	}
	const FGroomSpec* Hair = SharedCrown(Assets, MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Role) ^ 0x4A1B900Du), Role);
	return Hair ? Hair->GroomPath : FString();
}

// The skin of each head, averaged over forehead and cheeks of its own colour map (Tools/assets/face_tones.py). The body a
// distant figure is built on serves two heads, and the named people have none of their own there.
static FLinearColor FaceTone(const FString& FacePath)
{
	struct FTone { const TCHAR* Head; float R, G, B; };
	static const FTone Tones[] = {
		{TEXT("AverageFemale_Head01"), .332f, .150f, .107f}, {TEXT("AverageFemale_Head02"), .309f, .147f, .109f},
		{TEXT("AverageMale_Head01"), .141f, .048f, .020f}, {TEXT("AverageMale_Head02"), .141f, .042f, .016f},
		{TEXT("ShortFemale_Head01"), .188f, .070f, .042f}, {TEXT("ShortFemale_Head02"), .195f, .074f, .047f},
		{TEXT("ShortMale_Head01"), .242f, .109f, .070f}, {TEXT("ShortMale_Head02"), .231f, .102f, .067f},
		{TEXT("TallFemale_Head01"), .082f, .023f, .008f}, {TEXT("TallFemale_Head02"), .082f, .023f, .008f},
		{TEXT("TallMale_Head01"), .292f, .130f, .093f}, {TEXT("TallMale_Head02"), .323f, .147f, .107f},
		{TEXT("HeavysetFemale_Head01"), .631f, .296f, .212f}, {TEXT("HeavysetFemale_Head02"), .638f, .292f, .205f},
		{TEXT("HeavysetMale_Head01"), .497f, .202f, .117f}, {TEXT("HeavysetMale_Head02"), .527f, .216f, .127f},
		{TEXT("MHC_colonist"), .130f, .045f, .022f}, {TEXT("MHC_dock_master"), .078f, .027f, .017f},
		{TEXT("MHC_engineer"), .423f, .171f, .095f}, {TEXT("MHC_guard"), .117f, .044f, .027f},
		{TEXT("MHC_mechanic"), .102f, .040f, .024f}, {TEXT("MHC_medbay_medic"), .371f, .153f, .102f},
		{TEXT("MHC_merchant"), .462f, .195f, .117f}, {TEXT("MHC_meridian_citizen_a"), .366f, .147f, .089f},
		{TEXT("MHC_officer"), .521f, .235f, .165f}, {TEXT("MHC_pilot"), .133f, .041f, .017f},
		{TEXT("MHC_senate_aide"), .571f, .305f, .223f}, {TEXT("MHC_trader"), .051f, .018f, .010f}};
	for (const FTone& Tone : Tones) { if (FacePath.Contains(Tone.Head)) { return FLinearColor(Tone.R, Tone.G, Tone.B); } }
	return FLinearColor(.236f, .105f, .068f);
}

static bool OwnSkinTint()
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSkinTint"));
	return !bPrior;
}

/** Five dark heads have next to no blue in their maps (down to 1 : .27 : .10) and turned orange in the sun. They get the hue of
 *  the other heads as dark as they are, no lighter and no darker than before. White for everybody else. */
static FLinearColor BrownNotOrange(const FString& FacePath)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSkinHue"));
	const FLinearColor Tone = FaceTone(FacePath);
	if (bPrior || !OwnSkinTint() || Tone.B > .165f*Tone.R) { return FLinearColor::White; }
	const FLinearColor Brown(1.f, .36f, .19f);
	const float Red = Tone.GetLuminance()/Brown.GetLuminance();
	return FLinearColor(Red/Tone.R, Red*Brown.G/Tone.G, Red*Brown.B/Tone.B);
}

/** The few fairest heads came out chalk white in full sun. They are a little darker, in their own colour; everybody else stays as they are. */
static FLinearColor Shaded(const FString& FacePath, const FLinearColor& Tint)
{
	const float Fair = FaceTone(FacePath).GetLuminance();
	const float Kept = OwnSkinTint() && Fair > .14f ? (.14f+(Fair-.14f)*.26f)/Fair : 1.f;
	const FLinearColor Hue = BrownNotOrange(FacePath);
	return FLinearColor(Tint.R*Kept*Hue.R, Tint.G*Kept*Hue.G, Tint.B*Kept*Hue.B, Tint.A);
}

// CUTS in Tools/blender/build_street_wear.py.
static float StreetCut(const FString& Style)
{
	// (8 lies on the shoulders: only for hair that does. Layers and twisted locks end at the jaw like a bob.)
	struct FCut { const TCHAR* Style; float Cut; };
	static const FCut Cuts[] = {{TEXT("Fade"), 1.f}, {TEXT("LowPonytail"), 7.f}, {TEXT("Coil"), 2.f}, {TEXT("Curly"), 2.f}, {TEXT("SideSwept"), 3.f}, {TEXT("Bob"), 4.f}, {TEXT("StraightBangs"), 5.f}, {TEXT("Cornrows"), 6.f},
		{TEXT("PulledBack"), 6.f}, {TEXT("Updo"), 7.f}, {TEXT("Layered"), 4.f},
		{TEXT("Afro"), 2.f}, {TEXT("L_Straight"), 8.f}, {TEXT("Twisted"), 4.f}, {TEXT("Ponytail"), 6.f}, {TEXT("SlickBack"), 6.f}};
	for (const FCut& Cut : Cuts) { if (Style.Contains(Cut.Style)) { return Cut.Cut; } }
	return 1.f;
}

// How far a person's own shirt, coat and trim colours move the cloth of their outfit.
static constexpr float OwnDyeShare[] = {.44f, .37f, .29f};
static FLinearColor OwnDye(const FLinearColor& Woven, const FLinearColor& Tint, const float Strength)
{
	static const bool bFormerDyes = FParse::Param(FCommandLine::Get(), TEXT("PriorDyeMix"));
	// Palette tints drive a change of hue. Keep the reflectance
	// of the actual cloth, including the darker bound edges.
	const FVector3f Weave(Woven.R, Woven.G, Woven.B);
	const FVector3f Colour(Tint.R, Tint.G, Tint.B);
	const FVector3f Response(.2126f, .7152f, .0722f);
	const float BaseY = FMath::Max(.012f, FVector3f::DotProduct(Weave, Response));
	const float TargetY = FMath::Max(.012f, FVector3f::DotProduct(Colour, Response));
	const float Shade = FMath::Clamp(FMath::Sqrt(TargetY / BaseY), .61f, 1.51f);
	const FVector3f DyeColour = Colour * (BaseY * Shade / TargetY);
	// Mixing in a second, unrelated dye at full strength can
	// turn a saturated jacket grey. Let a tint move value
	// and hue more freely when the two yarns already agree.
	const float Agreement = FVector3f::DotProduct((Weave-FVector3f(BaseY)).GetSafeNormal(), (Colour-FVector3f(TargetY)).GetSafeNormal());
	const float TintShare = bFormerDyes ? Strength : Strength * (.26f+.50f*FMath::Max(0.f, Agreement));
	const FVector3f Result = FMath::Lerp(Weave, DyeColour, TintShare);
	const float Reflectance = FMath::Min(1.f, .71f / FMath::Max(.01f, Result.GetMax()));
	return FLinearColor(Result.X * Reflectance, Result.Y * Reflectance, Result.Z * Reflectance, 1.f);
}

/** The skin of this person as one colour, with the sheen it has close up. */
static FLinearColor SkinSeen(const FString& FacePath, const FLinearColor& ShadedTint)
{
	FLinearColor Seen = FaceTone(FacePath)*ShadedTint + FLinearColor(.028f, .025f, .018f, 0.f);
	Seen.A = 1.f;
	return Seen;
}

/** Cloth dyed by hand and worn for years: mint and sky blue tunics looked like pyjamas, and royal blue coats shone out of every crowd. Pale cloth keeps
 *  a breath of its colour, dark cloth a good deal. Uniforms stay as they are. -PriorBrightDyes: all as dyed. */
static void CalmDye(FString Dress, FLinearColor& Shirt, FLinearColor& Vest)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorBrightDyes"));
	Dress.RemoveFromStart(TEXT("MI_Orbital_"));
	static const TCHAR* const Uniforms[] = {TEXT("watch_"), TEXT("guard"), TEXT("crew_"), TEXT("quay"), TEXT("pilot"), TEXT("officer")};
	if (bPrior || Algo::AnyOf(Uniforms, [&Dress](const TCHAR* Cut) { return Dress.StartsWith(Cut); })) { return; }
	constexpr float Cold = .52f; // how pure dark blue and green may be: in blue shade the picture's own curve deepens them once more
	for (FLinearColor* Dye : {&Shirt, &Vest})
	{
		const float Y = FMath::Max(Dye->GetLuminance(), .001f), Most = Dye->GetMax(), Least = FMath::Min3(Dye->R, Dye->G, Dye->B);
		const float Strong = (Most-Least)/FMath::Max(Most, .001f); // 0 grey, 1 pure
		// (Warm cloth, sand, rust and ochre, is what the place is made of. The cold dyes are the loud ones.)
		const bool bWarm = Dye->R >= Dye->B;
		const float Pale = FMath::Clamp((Y-.10f)/.25f, 0.f, 1.f), May = bWarm ? FMath::Lerp(.90f, .48f, Pale) : FMath::Lerp(Cold, .17f, Pale);
		if (Strong > May) { *Dye = FMath::Lerp(FLinearColor(Y, Y, Y, Dye->A), *Dye, May/Strong); }
	}
}

static bool WideDyes()
{
	static const bool bWide = !FParse::Param(FCommandLine::Get(), TEXT("PriorDyes"));
	return bWide;
}

/** The weave, the dirt and the picture's curve make a dye about twice as pure as it goes in: petrol came out turquoise, olive grass green and ochre mustard
 *  (measured on a row of people in the sun). So it goes in greyer, green and blue most. */
static FLinearColor Muted(const FLinearColor& Dye)
{
	const float Y = Dye.GetLuminance();
	return FMath::Lerp(FLinearColor(Y, Y, Y, Dye.A), Dye, Dye.R > 1.1f*Dye.G ? .70f : .36f);
}

/** Side by side everybody stood in olive, grey green and brown: their own colours only tint the cloth of the outfit. Here a pair of dyes takes its place, light
 *  against dark, worn and calm. Coats and tunics of one cloth take one of the two. Trousers and overalls keep theirs. -PriorDyes: none of it. */
static void WideDye(FString Dress, const FSpaceMetaHumanAppearanceSpec& Spec, const bool bOneCloth, FLinearColor& Shirt, FLinearColor& Vest)
{
	if (!WideDyes()) { return; }
	Dress.RemoveFromStart(TEXT("MI_Orbital_"));
	static const TCHAR* const Cuts[] = {TEXT("rigger_"), TEXT("drifter_"), TEXT("broker_"), TEXT("hand_"), TEXT("tunic_"), TEXT("tabard_")};
	if (!Algo::AnyOf(Cuts, [&Dress](const TCHAR* Cut) { return Dress.StartsWith(Cut); })) { return; }
	static const FColor Pairs[][2] = {
		{FColor(0xd9, 0xd1, 0xbf), FColor(0x8e, 0x4a, 0x33)},	// off-white, rust
		{FColor(0xc6, 0xad, 0x80), FColor(0x4a, 0x5f, 0x73)},	// sand, slate blue
		{FColor(0xb5, 0x87, 0x42), FColor(0x3a, 0x3c, 0x40)},	// ochre, charcoal
		{FColor(0xbd, 0xbe, 0xb8), FColor(0x80, 0x3f, 0x39)},	// pale grey, dull red
		{FColor(0x66, 0x7c, 0x90), FColor(0xbc, 0xa3, 0x7a)},	// slate blue, sand
		{FColor(0xd6, 0xce, 0xbe), FColor(0xac, 0x7e, 0x3a)},	// off-white, ochre
		{FColor(0x87, 0x47, 0x40), FColor(0xa8, 0x9f, 0x8c)},	// dull red, putty
		{FColor(0x40, 0x42, 0x45), FColor(0xcc, 0xc4, 0xb1)},	// charcoal, off-white
		{FColor(0x56, 0x78, 0x78), FColor(0x9c, 0x7d, 0x57)},	// petrol, saddle
		{FColor(0x98, 0x58, 0x38), FColor(0x37, 0x47, 0x5a)},	// rust, deep blue
		{FColor(0xd0, 0xc3, 0xa3), FColor(0x62, 0x47, 0x59)},	// cream, plum
		{FColor(0x6e, 0x6e, 0x4b), FColor(0xc6, 0xba, 0x9c)},	// olive, cream
		{FColor(0x93, 0xa4, 0xae), FColor(0x60, 0x45, 0x34)}};	// faded sky, brown
	const uint32 Roll = MixAppearanceHash(static_cast<uint32>(Spec.Seed) ^ 0x510E527Fu);
	const auto& Pair = Pairs[Roll % static_cast<uint32>(UE_ARRAY_COUNT(Pairs))];
	const auto Aged = [Roll](const FColor& Dye, const int32 Shift, const float Alpha) { FLinearColor Out = Muted(FLinearColor(Dye))*FMath::Lerp(.84f, 1.12f, float((Roll >> Shift) & 255u)/255.f); Out.A = Alpha; return Out; };
	Shirt = Aged(Pair[bOneCloth && (Roll >> 24 & 1u) ? 1 : 0], 8, Shirt.A);
	Vest = bOneCloth ? Shirt : Aged(Pair[1], 16, Vest.A);
}

/**
 * Terracotta, brown and ochre shirts lay so close to their wearer's skin that people looked bare-chested under the vest. Such a
 * shirt is swapped for the first of a row of plain dyes that stands apart from this skin, and from the vest if one does.
 * Dress: name of the outfit. Coat and sleeves of one cloth change together. -PriorShirts leaves them.
 */
static void ShirtOffSkin(FString Dress, const FSpaceMetaHumanAppearanceSpec& Spec, const bool bOneCloth, FLinearColor& Shirt, FLinearColor& Vest)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorShirts"));
	if (bPrior || Spec.SkinSeen.A <= 0.f) { return; }
	Dress.RemoveFromStart(TEXT("MI_Orbital_"));
	static const TCHAR* const Cuts[] = {TEXT("rigger_"), TEXT("drifter_"), TEXT("broker_"), TEXT("hand_"), TEXT("tunic_"), TEXT("fitter_"), TEXT("tabard_")};
	if (!Algo::AnyOf(Cuts, [&Dress](const TCHAR* Cut) { return Dress.StartsWith(Cut); })) { return; }
	const auto Lab = [](const FLinearColor& C)
	{
		const auto F = [](const float V) { return V > .008856f ? FMath::Pow(V, 1.f/3.f) : 7.787f*V+16.f/116.f; };
		const float X = F((.4124f*C.R+.3576f*C.G+.1805f*C.B)/.9505f), Y = F(.2126f*C.R+.7152f*C.G+.0722f*C.B), Z = F((.0193f*C.R+.1192f*C.G+.9505f*C.B)/1.089f);
		return FVector3f(116.f*Y-16.f, 500.f*(X-Y), 200.f*(Y-Z));
	};
	// What the woven cloth shows of a dye (worn_colour in orbital_fabrics.py, fitted to within a step or two of an 8 bit screen).
	const auto Woven = [](const FLinearColor& Dye) { const auto W = [](const float V) { return .67f*FMath::Pow(FMath::Max(V, 0.f), 1.16f); }; return FLinearColor(W(Dye.R), W(Dye.G), W(Dye.B)); };
	const FVector3f Skin = Lab(Spec.SkinSeen), Outer = Lab(Woven(Vest)), Worn = Lab(Woven(Shirt));
	// Hue makes the skin, not lightness: sand and cream as light as a fair face read as cloth, terracotta much darker than it does
	// not (a plain distance of 25 swapped six shirts in ten, all the undyed ones among them).
	const float Hue = FMath::Sqrt(FMath::Square(Worn.Y-Skin.Y)+FMath::Square(Worn.Z-Skin.Z)), Strong = FMath::Sqrt(Worn.Y*Worn.Y+Worn.Z*Worn.Z);
	if (Hue >= (Strong > 17.f ? 16.f : 12.5f) || FMath::Abs(Worn.X-Skin.X) >= 28.f) { return; }
	constexpr float Apart = 22.f, OffVest = 14.f;
	// Bleached linen, pale grey, faded sky, slate, sea grey, indigo, petrol, moss, bottle green.
	static const FColor Dyes[] = {FColor(0xd6, 0xd0, 0xc3), FColor(0xb6, 0xbc, 0xba), FColor(0x94, 0xa7, 0xb2), FColor(0x5a, 0x6c, 0x80), FColor(0xa3, 0xb3, 0xab),
		FColor(0x3f, 0x4a, 0x64), FColor(0x36, 0x59, 0x5c), FColor(0x55, 0x61, 0x3f), FColor(0x38, 0x52, 0x3f)};
	constexpr int32 Count = static_cast<uint32>(UE_ARRAY_COUNT(Dyes));
	// (This comes after CalmDye, and faded sky and sea grey came out mint again.)
	const bool bMuted = WideDyes();
	const uint32 Own = MixAppearanceHash(static_cast<uint32>(Spec.Seed) ^ 0x51ED270Bu);
	for (const bool bMindVest : {!bOneCloth, false})
	{
		for (int32 I = 0; I < Count; ++I)
		{
			const FLinearColor Plain = FLinearColor::FromSRGBColor(Dyes[(Own+I)%Count]), Dye = (bMuted ? Muted(Plain) : Plain) * (.90f+.16f*static_cast<float>((Own>>8)%100u)/100.f);
			const FVector3f Seen = Lab(Woven(Dye));
			if (FVector3f::Dist(Seen, Skin) < Apart || (bMindVest && FVector3f::Dist(Seen, Outer) < OffVest)) { continue; }
			Shirt = FLinearColor(Dye.R, Dye.G, Dye.B, 1.f);
			if (bOneCloth) { Vest = Shirt; }
			return;
		}
	}
}

// Grey hair went to one in four, whoever it was: silver on faces of twenty-five, brown on faces of seventy. It goes by the face now.
static void HairByAge(const FString& FacePath, const int32 Seed, FSpaceMetaHumanAppearanceSpec& Spec)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorHairAge"));
	if (bPrior || FacePath.IsEmpty()) { return; }
	const auto Is = [&FacePath](const TCHAR* Head) { return FacePath.Contains(FString(TEXT("/"))+Head+TEXT("/Face/")); };
	const float Own = float(MixAppearanceHash(static_cast<uint32>(Seed) ^ 0x6A09E667u) % 1000u)/1000.f;
	// How far the grey has gone: everything over 65, a third to three quarters around 45, a touch at the end of the thirties.
	const float Gone = Is(TEXT("MHC_merchant")) ? 1.f : Is(TEXT("MHC_medbay_medic")) ? .88f
		: Is(TEXT("MHC_guard")) || Is(TEXT("MHC_meridian_citizen_a")) ? FMath::Lerp(.30f, .75f, Own)
		: Is(TEXT("TallMale_Head02")) || Is(TEXT("MHC_officer")) ? FMath::Lerp(0.f, .30f, Own) : 0.f;
	if (Spec.HairGreyAmount > .2f)      // (a grey preset: back to the colour it was before)
	{
		Spec.HairTint = Own < .5f ? FLinearColor(.13f, .095f, .075f) : FLinearColor(.26f, .19f, .14f);
		Spec.HairMelanin = Own < .5f ? .76f : .56f;
		Spec.HairRedness = .12f;
	}
	// Ginger and blond fell on everybody alike. On dark skin they are dyed, and few do that.
	static const bool bPriorSkin = FParse::Param(FCommandLine::Get(), TEXT("PriorHairBySkin"));
	const float Fair = FaceTone(FacePath).GetLuminance(), Dyed = static_cast<float>(MixAppearanceHash(static_cast<uint32>(Seed) ^ 0x3C6EF372u) % 1000u)/1000.f;
	const float Darkest = bPriorSkin ? 0.f : Fair < .10f ? .72f : Fair < .15f ? .50f : 0.f;
	if (Spec.HairMelanin < Darkest && Dyed > (Fair < .10f ? .08f : .16f))
	{
		const float Deep = Fair < .10f ? .5f+.5f*Own : .8f*Own;
		Spec.HairTint = FMath::Lerp(FLinearColor(.20f, .13f, .09f), FLinearColor(.055f, .043f, .040f), Deep);
		Spec.HairMelanin = FMath::Lerp(.62f, .90f, Deep);
		Spec.HairRedness = .12f;
	}
	const FLinearColor Silver = FLinearColor(.46f, .455f, .445f);
	Spec.HairTint = FMath::Lerp(Spec.HairTint, Silver, Gone);
	Spec.HairMelanin = FMath::Lerp(Spec.HairMelanin, .20f, Gone);
	Spec.HairRedness = FMath::Lerp(Spec.HairRedness, .04f, Gone);
	Spec.HairGreyAmount = .78f*Gone;
}

// What a head of hair of this pigment looks like as one painted surface, from ten people filmed close up in the sun: strands
// shade each other, and the melanin that is left under the dye takes the blue and half the green out of grey.
static FLinearColor HairFromAfar(const FLinearColor& Fibre, const float Silver)
{
	const float Red = FMath::Max(Fibre.R, .001f);
	const float Seen = .5f*Red*Red/((Red+.06f)*(1.f+2.2f*Red));
	const float Green = Fibre.G/Red, Blue = Fibre.B/Red;
	return FMath::Lerp(FLinearColor(Seen, Seen*Green*(1.f-.48f*FMath::Clamp((Green-.26f)/.55f, 0.f, 1.f)), Seen*Blue*(1.f-.78f*FMath::Clamp((Blue-.1f)/.35f, 0.f, 1.f)), 1.f), FLinearColor(Seen, Seen*Green, Seen*Blue, 1.f), Silver);
}

void SpaceMetaHuman::PaintStreetFigure(UMaterialInstanceDynamic* Paint, const FString& Role, const int32 Seed, const FString& RegionHint)
{
	const FRoleAssets* Assets = Paint ? RenderModel(Role, Seed) : nullptr;
	if (!Assets) { return; }
	FSpaceMetaHumanAppearanceSpec Spec = ResolveAppearanceSpec(Role, Seed, RegionHint);
	HairByAge(Assets->FacePath, Seed, Spec);
	// -PriorFarSkin: with a sheen on top, from the time when dark skin was still orange close up. Since that has its own brown
	// (BrownNotOrange) the sheen made dark faces two to three times lighter from afar than they are.
	static const bool bPriorSkin = FParse::Param(FCommandLine::Get(), TEXT("PriorFarSkin"));
	// (A trace of it stays: without any, dark skin turned redder as one stepped back, measured on one person at the moment of the change.)
	const FLinearColor Sheen = bPriorSkin ? FLinearColor(.028f, .025f, .018f, 0.f) : FLinearColor(.003f, .006f, .0075f, 0.f);
	Paint->SetVectorParameterValue(TEXT("SkinTone"), FaceTone(Assets->FacePath)*Shaded(Assets->FacePath, Spec.SkinTint)+Sheen);
	// -PriorFarTone: grey heads, and everybody in the plain colours of their outfit until one came near.
	static const bool bPriorFar = FParse::Param(FCommandLine::Get(), TEXT("PriorFarTone"));
	const FLinearColor Fibre = HairPigment(Spec.HairTint);
	Paint->SetVectorParameterValue(TEXT("HairTone"), bPriorFar ? Fibre : HairFromAfar(Fibre, Silvered(Spec.HairGreyAmount)));
	const auto WovenOf = [&](const TCHAR* Cloth)
	{
		FLinearColor Woven(0.f, 0.f, 0.f);
		return !bPriorFar && Paint->GetVectorParameterValue(FMaterialParameterInfo(FName(*(FString(TEXT("Base")) + Cloth))), Woven) ? Woven : FLinearColor(0.f, 0.f, 0.f);
	};
	const auto Own = [&](const TCHAR* Cloth, const FLinearColor& Woven, const FLinearColor& Dyed, const float Depth)
	{
		if (Woven.GetMax() <= 0.f) { return; }
		const auto Change = [Depth](const float To, const float From) { return FMath::Pow(FMath::Max(To, .0007f)/FMath::Max(From, .0007f), Depth); };
		Paint->SetVectorParameterValue(FName(*(FString(TEXT("Own")) + Cloth)), FLinearColor(Change(Dyed.R, Woven.R), Change(Dyed.G, Woven.G), Change(Dyed.B, Woven.B)));
	};
	const FString BodyName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->BodyPath));
	const FString Dress = DutyCut(BodyName, Assets->bIsCrowdSample, Role, RegionHint, Seed);
	// (The depth of the dye, as worn_colour in orbital_fabrics.py has it. Trim is hardly woven and takes the colour as it is.)
	const FLinearColor Drill = WovenOf(TEXT("Drill")), Second = WovenOf(TEXT("Second")), Accent = WovenOf(TEXT("Accent"));
	FLinearColor Shirt = OwnDye(Drill, Spec.TorsoColor, OwnDyeShare[0]), Vest = OwnDye(Second, Spec.JacketColor, OwnDyeShare[1]);
	Spec.SkinSeen = SkinSeen(Assets->FacePath, Shaded(Assets->FacePath, Spec.SkinTint));
	if (Drill.GetMax() > 0.f) { CalmDye(Dress, Shirt, Vest); WideDye(Dress, Spec, Drill.Equals(Second, .002f), Shirt, Vest); ShirtOffSkin(Dress, Spec, Drill.Equals(Second, .002f), Shirt, Vest); }
	Own(TEXT("Drill"), Drill, Shirt, 1.22f);
	Own(TEXT("Second"), Second, Vest, 1.22f);
	Own(TEXT("Accent"), Accent, OwnDye(Accent, Spec.TrimAccentColor, OwnDyeShare[2]), 1.f);
	// The watch's armour cloth swallows light close up; painted flat it came out bright blue (measured in sun and in shade).
	if (!bPriorFar && (Dress == TEXT("guard") || Dress.StartsWith(TEXT("watch_"))))
	{
		// (Measured again beside the near figure in sun and in shade once that had its own dye: navy, where the far one stood in black.)
		Paint->SetVectorParameterValue(TEXT("OwnDrill"), FLinearColor(.44f, .57f, .82f));
		Paint->SetVectorParameterValue(TEXT("OwnSecond"), FLinearColor(.56f, .62f, .68f));
	}
	static const bool bPriorTone = FParse::Param(FCommandLine::Get(), TEXT("PriorClothTone"));
	if (bPriorTone) { Paint->SetScalarParameterValue(TEXT("DyeDepth"), 1.f); }
	// Under a hat there is no hair close up. The closest cut fills the edge of the hat.
	float Cut = 6.f;
	if (SpaceHeadwear::Pick(Dress, Role, RegionHint, Seed).IsEmpty())
	{
		FString Style;
		for (const FGroomSpec& Groom : Assets->Grooms) { if (IsHeadHairGroom((Groom.Name+TEXT("_")+Groom.GroomPath).ToLower())) { Style = Groom.GroomPath; break; } }
		if (Style.IsEmpty())
		{
			if (const FGroomSpec* Shared = SharedCrown(Assets, MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Role) ^ 0x4A1B900Du), Role)) { Style = Shared->GroomPath; }
		}
		Cut = StreetCut(FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Style)));
		// (Up on the crown with a fringe. Figures from before that cut wear the knot at the nape.)
		if (float Known = 0.f; Style.EndsWith(TEXT("Hair_S_Updo")) && Paint->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Bearded")), Known) && Known > 1.5f) { Cut = 11.f; }
	}
	// A beard, 16 more, a moustache, 32 (FOLD in Tools/unreal/import_street_wear.py).
	if (float Bearded = 0.f; !Assets->bIsFemale && Paint->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Bearded")), Bearded) && Bearded > .5f)
	{
		bool bOwn = false, bBeard = false, bLip = false;
		for (const FGroomSpec& Groom : Assets->Grooms)
		{
			const FString Name = (Groom.Name+TEXT("_")+Groom.GroomPath).ToLower();
			bBeard |= IsBeardGroom(Name); bLip |= IsMustacheGroom(Name);
			bOwn |= bBeard || bLip;
		}
		if (!bOwn)
		{
			const uint32 GroomSeed = MixAppearanceHash(static_cast<uint32>(Seed) ^ GetTypeHash(Role) ^ 0x4A1B900Du);
			const uint32 Roll = FacialRoll(GroomSeed);
			// (Stubble is nothing one sees from here.)
			FGroomSpec Beard, Mustache;
			const bool bStubble = CrownBeard(Assets, MixAppearanceHash(GroomSeed ^ 0xB3A4D003u), Beard, Mustache) && Beard.Name.Contains(TEXT("Stubble"));
			bBeard = Roll < 42u && !bStubble; bLip = Roll < 32u && !bStubble;
		}
		Cut += (bBeard ? 16.f : 0.f)+(bLip ? 32.f : 0.f);
	}
	Paint->SetScalarParameterValue(TEXT("Cut"), Cut);
	// -BrokenHair: locks and a loose outline instead of smooth caps (LOCKS in Tools/unreal/import_street_wear.py).
	static const bool bLocks = FParse::Param(FCommandLine::Get(), TEXT("BrokenHair"));
	if (bLocks) { Paint->SetScalarParameterValue(TEXT("Broken"), 1.f); }
}

TConstArrayView<const TCHAR*> SpaceMetaHuman::Trades()
{
	// (Among them some nobody has written an alias for: they take whoever the last resort of PickRole gives them.)
	static const TCHAR* const All[] = {
		TEXT("colonist"), TEXT("citizen"), TEXT("civilian"), TEXT("trader"), TEXT("merchant"), TEXT("mechanic"), TEXT("engineer"), TEXT("guard"), TEXT("senate_aide"),
		TEXT("medbay_medic"), TEXT("medic"), TEXT("officer"), TEXT("commander"), TEXT("pilot"), TEXT("dock_master"), TEXT("dockhand"), TEXT("docker"), TEXT("meridian_citizen_a"),
		TEXT("meridian_citizen_b"), TEXT("traveller"), TEXT("worker"), TEXT("hand"), TEXT("miner"), TEXT("miner_foreman"), TEXT("tech"), TEXT("refinery_tech"), TEXT("deck_crew"),
		TEXT("crew"), TEXT("scientist"), TEXT("surveyor"), TEXT("smuggler"), TEXT("outlaw"), TEXT("raider"), TEXT("pirate"), TEXT("scout"), TEXT("security"),
		TEXT("watch"), TEXT("marine"), TEXT("marine_trooper"), TEXT("gunner"), TEXT("captain"), TEXT("shuttle_captain"), TEXT("bartender"), TEXT("barista"), TEXT("shopkeeper"),
		TEXT("vendor"), TEXT("patron"), TEXT("farmer"), TEXT("cargo_loader"), TEXT("flight_controller"), TEXT("courier"), TEXT("scrapper"), TEXT("quartermaster"), TEXT("soukmerchant"),
		TEXT("water_merchant"), TEXT("marketvendor"), TEXT("lounge_guest"), TEXT("gate_guard"), TEXT("concord_guard"), TEXT("smuggler_lookout"), TEXT("navigator"), TEXT("leader"), TEXT("grower"),
		TEXT("trooper"), TEXT("boarder"), TEXT("mercenary"), TEXT("bounty_hunter"), TEXT("nomad"), TEXT("noble"), TEXT("dignitary"), TEXT("executive"), TEXT("senator"),
		TEXT("chief_engineer"), TEXT("starport_pilot"), TEXT("barkeep"), TEXT("recon_scout"), TEXT("citadel_commander"), TEXT("stranger")};
	return MakeArrayView(All);
}

int32 SpaceMetaHuman::AuditStreetFigures()
{
	int32 Asked = 0, None = 0, Differ = 0;
	TMap<FString, int32> Without, Wrong;
	for (const TCHAR* Role : Trades())
	{
		for (const TCHAR* Region : {TEXT(""), TEXT("meridian"), TEXT("mos_karran"), TEXT("ship")})
		{
			for (int32 Try = 0; Try < 60; ++Try)
			{
				const int32 Seed = 7919+Try*104729;
				const FRoleAssets* Near = RenderModel(Role, Seed);
				if (!Near || Near->BodyPath.IsEmpty()) { continue; }
				++Asked;
				if (Near->BodyPath.Contains(TEXT("Heavyset")) || (BearsArms(Role) && Near->BodyPath.Contains(TEXT("ShortFemale_"))))
				{
					++Differ; ++Wrong.FindOrAdd(FString(TEXT("a build nobody should have: "))+Role+TEXT(" on ")+FPackageName::GetShortName(Near->BodyPath));
					continue;
				}
				const FString Far = StreetFigure(Role, Seed, Region);
				const FString Body = OrbitalCut(FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Near->BodyPath)), Near->bIsCrowdSample);
				if (Far.IsEmpty())
				{
					// Nobody has a figure without a cut: the plain old townspeople stand in, whoever they look like.
					++None; ++Without.FindOrAdd(FString(Role)+TEXT(" ")+Region+TEXT(" on ")+Body);
					continue;
				}
				FString Name = FPackageName::GetShortName(Far);
				const bool bSecond = Name.RemoveFromEnd(TEXT("_head02")), bWants = Near->bIsCrowdSample && Near->FacePath.Contains(TEXT("_Head02"), ESearchCase::IgnoreCase);
				const FLinearColor Unknown = FaceTone(FString());
				const TCHAR* Fault = !Name.EndsWith(Body) ? TEXT("another body") : Near->bIsCrowdSample && Near->bIsFemale != Body.Contains(TEXT("female")) ? TEXT("another sex")
					: bSecond != bWants ? TEXT("the other head") : FaceTone(Near->FacePath) == Unknown ? TEXT("no skin tone of its own") : nullptr;
				if (Fault) { ++Differ; ++Wrong.FindOrAdd(FString(Fault)+TEXT(": ")+Name); }
			}
		}
	}
	UE_LOG(LogSpaceMetaHuman, Display, TEXT("[far-pairs] %d people asked, %d differ from their figure in the distance, %d have none"), Asked, Differ, None);
	for (const TMap<FString, int32>* List : {&Wrong, &Without})
	{
		TArray<FString> Lines;
		for (const auto& Pair : *List) { Lines.Add(FString::Printf(TEXT("%s (%d)"), *Pair.Key, Pair.Value)); }
		Lines.Sort();
		for (int32 I = 0; I < Lines.Num(); I += 12)
		{
			TArray<FString> Some(Lines.GetData()+I, FMath::Min(12, Lines.Num()-I));
			UE_LOG(LogSpaceMetaHuman, Display, TEXT("[far-pairs] %s: %s"), List == &Wrong ? TEXT("differs") : TEXT("none"), *FString::Join(Some, TEXT(", ")));
		}
	}
	return Differ+None;
}

USceneComponent* SpaceMetaHuman::PutOnHeadwear(USkeletalMeshComponent* Body, AActor* Owner, const FString& Role, const int32 Seed, const FString& RegionHint)
{
	const FRoleAssets* Assets = Body ? RenderModel(Role, Seed) : nullptr;
	if (!Assets || Assets->BodyPath.IsEmpty()) { return nullptr; }
	const FString BodyName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->BodyPath));
	UStaticMeshComponent* Hat = SpaceHeadwear::PutOn(Body, Owner, SpaceHeadwear::Pick(DutyCut(BodyName, Assets->bIsCrowdSample, Role, RegionHint, Seed), Role, RegionHint, Seed), Seed, 1.09);
	if (Hat) { Hat->RegisterComponent(); }
	return Hat;
}

TSharedPtr<FStreamableHandle> SpaceMetaHuman::StreamAppearance(const FString& Role, const int32 Seed, const FString& RegionHint)
{
	const FRoleAssets* Assets = RenderModel(Role, Seed);
	if (!Assets) { return {}; }
	TArray<FSoftObjectPath> Paths;
	const auto Add = [&Paths](const FString& Path, bool bGroom = false)
	{
		if (Path.IsEmpty()) { return; }
		const FString Object = NormalizeObjectPath(Path);
		const auto Soft = FSoftObjectPath(Object);
		if (!Soft.IsValid()) { return; }
		if (UObject* Loaded = Soft.ResolveObject())
		{
			if (bGroom && FResidentHair::NeedsPreparation(Loaded)) { Paths.AddUnique(Soft); }
		}
		else if (SafeDoesPackageExist(Soft.GetLongPackageName()))
		{
			Paths.AddUnique(Soft);
		}
	};
	Add(Assets->BodyPath);
	Add(Assets->FacePath);
	if (const FString Head = FaceScans::Match(Assets->FacePath); !Head.IsEmpty())
	{
		for (const auto& Map : FaceScans::Maps) { Add(FaceScans::Root(Head) + Map.Texture); }
	}
	for (const auto& Map : AgedMaps) { Add(AgedMap(Assets->FacePath, Map.Value)); }
	Add(SpacePortOptics::Select(Role,Seed,Assets->bIsCrowdSample));
	for (const FString& Mat : Assets->BodyMaterials) { Add(Mat); }
	for (const FString& Mat : Assets->FaceMaterials) { Add(Mat); }
	const auto RequestGroom = [&Add](const FGroomSpec& Spec)
	{
		Add(Spec.GroomPath, true);
		Add(Spec.BindingPath, true);
		for (const FString& Mat : Spec.MaterialPaths) { Add(Mat); }
	};
	bool bHair = false, bBrow = false, bFacial = false;
	for (const FGroomSpec& Spec : Assets->Grooms)
	{
		if (BarelyThere(Assets, Spec)) { continue; }
		const FString Lower = (Spec.Name + TEXT("_") + Spec.GroomPath).ToLower();
		bHair |= IsHeadHairGroom(Lower);
		bBrow |= IsEyebrowGroom(Lower);
		bFacial |= IsBeardGroom(Lower) || IsMustacheGroom(Lower);
		RequestGroom(WithHairs(Assets, Spec));
	}
	VisitSharedGrooms(Role, Seed, Assets, bHair, bBrow, bFacial, RequestGroom);
	const FString BodyName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Assets->BodyPath));
	const FString Cut = DutyCut(BodyName, Assets->bIsCrowdSample, Role, RegionHint, Seed);
	if (!Cut.IsEmpty() && FPackageName::DoesPackageExist(OrbitalPackage(Cut)))
	{
		Add(OrbitalPackage(Cut));
		if (const FString Hat = SpaceHeadwear::Pick(Cut, Role, RegionHint, Seed); !Hat.IsEmpty()) { Add(SpaceHeadwear::Package(Hat)); }
	}
	else if (IsFleetOfficer(Role))
	{
		Add(TEXT("/Game/MetaHumans/CustomOutfits/NavalOfficer/SKM_MH_NavalOfficer_Uniform"));
	}
	else if (IsPacketCrew(Role))
	{
		Add(TEXT("/Game/MetaHumans/CustomOutfits/Smuggler/SKM_MH_Smuggler_Outfit"));
	}
	// The first service pose used to block the game thread on three or
	// four small packages just after the attendant's rig was installed.
	if (SpaceCounterItems::Serves(Role) && SpaceCounterItems::Prefetch())
	{
		for (const TCHAR* Id : SpaceCounterItems::Parts)
		{
			FSpaceHeldPropMountSpec Spec;
			if (FindHeldPropMountSpec(FName(Id), Spec) && Spec.MeshPath) { Add(Spec.MeshPath); }
		}
	}
	if (Paths.IsEmpty()) { return {}; }
	return UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths));
}

bool SpaceMetaHuman::IsAppearanceReady(const TSharedPtr<FStreamableHandle>& Request)
{
	return !Request || Request->WasCanceled() || (Request->HasLoadCompleted() && FResidentHair::Ready(*Request));
}

namespace
{
	/** Asks for the shaders of a hairstyle before it registers. The engine keeps hair out of the picture until they are
	 *  there, so a style that had to wait is written down with its time: that is how long somebody stood there without it. */
	void AskForHairShaders(UGroomComponent& Hair)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorHairShaders"));
		if (bPrior) { return; }
		Hair.PrecachePSOs();
		if (!Hair.IsPSOPrecaching()) { return; }
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Weak = TWeakObjectPtr<UGroomComponent>(&Hair), Asked = FPlatformTime::Seconds(), Frames = 0](float) mutable
			{
				const UGroomComponent* Now = Weak.Get();
				++Frames;
				if (Now && Now->IsPSOPrecaching()) { return true; }
				UE_LOG(LogSpaceMetaHuman, Display, TEXT("[hair] shaders of %s ready after %.0f ms, %d frames, %s"),
					Now ? *GetNameSafe(Now->GroomAsset) : TEXT("a style that has gone"), (FPlatformTime::Seconds() - Asked) * 1000., Frames,
					Now && Now->WasRecentlyRendered(1.f) ? TEXT("in view") : TEXT("out of view"));
				return false;
			}));
	}
}

bool SpaceMetaHuman::ApplyToCharacter(USkeletalMeshComponent* BodyMesh, AActor* Owner, const FString& Role, const int32 Seed,
	const bool bHideHeadForFirstPerson, TArray<USceneComponent*>& OutExtraParts, const FString& RegionHint, const bool bResident)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceAssembleResident);
	static const bool bProfileSpawns = FParse::Param(FCommandLine::Get(), TEXT("ResidentSpawnStats"));
	const auto TimeMs = [bResident]() { return bResident && bProfileSpawns ? FPlatformTime::Seconds() * 1000. : 0.; };
	const double StartMs = TimeMs();
	if (!BodyMesh || !Owner)
	{
		return false;
	}
	FRoleAssets* Assets = RenderModel(Role, Seed);
	if (!Assets)
	{
		return false;
	}
	PopulateFromBlueprint(*Assets);
	USkeletalMesh* BodyAsset = LoadAssetSafe<USkeletalMesh>(Assets->BodyPath);
	if (!BodyAsset)
	{
		return false;
	}

	// Clean up any previously attached MetaHuman parts before re-applying.
	for (USceneComponent* OldPart : OutExtraParts)
	{
		if (OldPart)
		{
			OldPart->DestroyComponent();
		}
	}
	OutExtraParts.Reset();

	// Assemble resident rigs before the first body proxy is built. A nested
	// SetSkeletalMesh otherwise briefly installs an unmasked skin, then
	// discards that proxy as soon as the outfit and lights are ready.
	static const bool bRenderDrivers = FParse::Param(FCommandLine::Get(), TEXT("RenderResidentDrivers"));
	static const bool bPortraitBounce = !FParse::Param(FCommandLine::Get(), TEXT("NoPortraitBounce"));
	const bool bStageResident = bResident && !bRenderDrivers;
	TOptional<FRenderStateRecreator> DeferredBody;
	const auto PrepareLighting = [bStageResident](UPrimitiveComponent* Part)
	{
		if (bStageResident && bPortraitBounce) { Part->SetLightingChannels(true, true, false); }
	};
	// A multi-LOD leader uses its own scene proxy to select the face and
	// garment LOD. Keep that path intact, including its screen-size history.
	const bool bPoseOnlyCandidate = bStageResident && BodyAsset->GetLODNum() == 1 && !Assets->FacePath.IsEmpty();
	if (bStageResident)
	{
		DeferredBody.Emplace(BodyMesh);
		PrepareLighting(BodyMesh);
		// Change visibility before attaching children. The non-propagating
		// setter still dirties the render state of any existing descendants.
		BodyMesh->SetVisibility(!bPoseOnlyCandidate, false);
		// In UE 5.8 CalcMeshBound uses bCastHiddenShadow to retain animated
		// bounds while hidden. CastShadow stays off for the masked driver,
		// so the suit inherits live bounds without adding a shadow caster.
		BodyMesh->SetCastHiddenShadow(bPoseOnlyCandidate);
	}

	// Garments, hands and the hidden pose driver have no groom roots or
	// active cloth simulation. Skin them inline, avoiding a compute pass
	// and a persistent cache allocation per section in a busy concourse.
	// Keep the head on the skin cache for the deforming hair cards.
	static const bool bCacheWardrobe = FParse::Param(FCommandLine::Get(), TEXT("CacheWardrobe"));
	const auto SkinWardrobe = [bResident](USkeletalMeshComponent* Comp, const USkeletalMesh* Shape)
	{
		if (bResident && !bCacheWardrobe)
		{
			Comp->SkinCacheUsage.Init(ESkinCacheUsage::Disabled, Shape->GetLODNum());
		}
	};
	if (!Assets->FacePath.IsEmpty()) { SkinWardrobe(BodyMesh, BodyAsset); }
	BodyMesh->SetSkeletalMesh(BodyAsset);
	BodyMesh->SetRenderInMainPass(true);
	BodyMesh->SetRenderInDepthPass(true);
	BodyMesh->SetCastShadow(true);
	ApplyMaterialOverrides(BodyMesh, Assets->BodyMaterials);
	const double BodyMs = TimeMs();

	const auto AttachSkelPart = [&](const FString& MeshPath, const TArray<FString>& MatOverrides,
		const bool bHeadPart, const bool bPendingUniform = false) -> USkeletalMeshComponent*
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigSkinnedPart);
		USkeletalMesh* PartMesh = LoadAssetSafe<USkeletalMesh>(MeshPath);
		if (!PartMesh || PartMesh == BodyAsset)
		{
			return nullptr;
		}
		USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(Owner);
		Comp->SetupAttachment(BodyMesh);
		if (!bHeadPart) { SkinWardrobe(Comp, PartMesh); }
		Comp->SetSkeletalMesh(PartMesh);
		ApplyMaterialOverrides(Comp, MatOverrides);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCullDistance(BodyMesh->LDMaxDrawDistance);
		Comp->VisibilityBasedAnimTickOption = BodyMesh->VisibilityBasedAnimTickOption;
		Comp->bEnableUpdateRateOptimizations = BodyMesh->bEnableUpdateRateOptimizations;
		Comp->SetBoundsScale(FMath::Max(BodyMesh->BoundsScale, 1.10f));
		if (!bPendingUniform) { Comp->SetLeaderPoseComponent(BodyMesh); }
		if (bHeadPart)
		{
			// After the body from the start: an order given in the middle of a frame only counts from the next one,
			// and a face that comes near just then is drawn once a frame behind its collar.
			static const bool bPriorFaceOrder = FParse::Param(FCommandLine::Get(), TEXT("PriorFaceOrder"));
			if (!bPriorFaceOrder) { Comp->AddTickPrerequisiteComponent(BodyMesh); }
			// Run the native RigLogic pass once. The generated post-process
			// graph copies unmasked shoulder joints back from the source body.
			if (!FParse::Param(FCommandLine::Get(), TEXT("UseMetaHumanFacePostProcess")) && !Comp->GetDisablePostProcessBlueprint())
			{
				Comp->ToggleDisablePostProcessBlueprint();
			}
			// RigLogic produces hundreds of scalar curves. Dispatch each to
			// the materials that use it, without creating dynamic overrides
			// for every other eye, tear line or tooth material every tick.
			static const bool bBroadcastFaceCurves = FParse::Param(FCommandLine::Get(), TEXT("BroadcastFaceCurves"));
			Comp->bEnableMaterialParameterCaching = !bBroadcastFaceCurves;
			Comp->ComponentTags.Add(HeadPartTag);
			Comp->SetCastHiddenShadow(bHideHeadForFirstPerson);
			Comp->SetOwnerNoSee(bHideHeadForFirstPerson);
			Comp->SetHiddenInGame(bHideHeadForFirstPerson, false);
		}
		PrepareLighting(Comp);
		if (!bPendingUniform) { Comp->RegisterComponent(); }
		OutExtraParts.Add(Comp);
		return Comp;
	};

	USkeletalMeshComponent* FaceComp = nullptr;
	if (!Assets->FacePath.IsEmpty())
	{
		FaceComp = AttachSkelPart(Assets->FacePath, Assets->FaceMaterials, true);
		if (FaceComp)
		{
			FaceComp->ComponentTags.AddUnique(FacePartTag);
		}
	}

	const double FaceMs = TimeMs();
	// Attach UE 5.8 MetaHuman Grooms (Hair, Eyebrows, Beard, Mustache, Eyelashes, Peachfuzz) to the Face mesh.
	// IMPORTANT:
	//   1. Assign GroomAsset, BindingAsset, bUseCards, ForcedLOD=0, and OverrideMaterials BEFORE
	//      RegisterComponent() so UGroomComponent::OnRegister() executes UE 5.8's canonical Blueprint
	//      InitResources() + OnAttachmentChanged() + CreateSceneProxy() path with valid scene & parent!
	//   2. Never force bUseCards=true when the groom asset lacks valid Cards geometry.
	//   3. Requires r.SkinCache.CompileShaders=True in Config/DefaultEngine.ini for SkeletalMesh bindings.
	USceneComponent* GroomParent = FaceComp ? static_cast<USceneComponent*>(FaceComp) : static_cast<USceneComponent*>(BodyMesh);
	int32 AttachedGroomCount = 0;
	// Whatever is on the head covers the hairline, the ears and the nape, so the hair stays off.
	const FString Hat = bHideHeadForFirstPerson || !FaceComp ? FString()
		: SpaceHeadwear::Pick(DutyCut(BodyAsset->GetName(), Assets->bIsCrowdSample, Role, RegionHint, Seed), Role, RegionHint, Seed);
	if (UStaticMeshComponent* Worn = SpaceHeadwear::PutOn(FaceComp, Owner, Hat, Seed))
	{
		PrepareLighting(Worn);
		Worn->RegisterComponent();
		OutExtraParts.Add(Worn);
		UE_LOG(LogSpaceMetaHuman, Display, TEXT("[headwear] %s Role=%s Seed=%d"), *Hat, *Role, Seed);
	}
	const auto AttachGroomSpec = [&](const FGroomSpec& GSpec) -> bool
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigGroom);
		if (!Hat.IsEmpty() && IsHeadHairGroom((GSpec.Name + TEXT("_") + GSpec.GroomPath).ToLower())) { return true; }
		UGroomAsset* GroomAsset = LoadAssetSafe<UGroomAsset>(GSpec.GroomPath);
		if (!GroomAsset)
		{
			UE_LOG(LogSpaceMetaHuman, Warning,
				TEXT("[MetaHuman] Groom load FAILED Role='%s' Name='%s' Path='%s'"),
				*Role, *GSpec.Name, *GSpec.GroomPath);
			return false;
		}
		const auto ComputeRefBoneComponentTransform = [](const USkeletalMesh* Mesh, const FName BoneName, FTransform& OutCS) -> bool
		{
			if (!Mesh)
			{
				return false;
			}
			const FReferenceSkeleton& RefSkel = Mesh->GetRefSkeleton();
			int32 BoneIdx = RefSkel.FindBoneIndex(BoneName);
			if (BoneIdx == INDEX_NONE)
			{
				return false;
			}
			const TArray<FTransform>& RefPose = RefSkel.GetRefBonePose();
			FTransform Accum = FTransform::Identity;
			while (BoneIdx != INDEX_NONE)
			{
				Accum = Accum * RefPose[BoneIdx];
				BoneIdx = RefSkel.GetParentIndex(BoneIdx);
			}
			OutCS = Accum;
			return true;
		};

		const USkeletalMesh* TargetMesh = FaceComp
			? FaceComp->GetSkeletalMeshAsset()
			: BodyMesh->GetSkeletalMeshAsset();
		UGroomBindingAsset* BindingAsset = LoadAssetSafe<UGroomBindingAsset>(GSpec.BindingPath);
		const USkeletalMesh* SourceGroomAuthoringMesh = nullptr;
		if (BindingAsset)
		{
			SourceGroomAuthoringMesh = BindingAsset->GetTargetSkeletalMesh()
				? BindingAsset->GetTargetSkeletalMesh()
				: BindingAsset->GetSourceSkeletalMesh();
			const bool bCompatibleGroom = UGroomBindingAsset::IsCompatible(GroomAsset, BindingAsset, false);
			const bool bCompatibleMesh = (TargetMesh != nullptr)
				&& UGroomBindingAsset::IsCompatible(TargetMesh, BindingAsset, false);
			// Require exact face-mesh asset match: UE's IsCompatible() only verifies skeleton compatibility,
			// so binding a hero MetaHuman's GroomBindingAsset onto a CrowdSample FaceMesh (different vertex
			// positions/topology) warps hair cards sideways down onto the neck/shoulder.
			const bool bExactFaceMatch = TargetMesh && BindingAsset->GetTargetSkeletalMesh() == TargetMesh;
			if (!bCompatibleGroom || !bCompatibleMesh || !bExactFaceMatch)
			{
				// Cross-mesh binding mismatch (e.g. MHC_* binding on a CrowdSample FaceMesh):
				// fall back cleanly to rigid head-socket attachment offset by the source authoring head bone inverse.
				BindingAsset = nullptr;
			}
		}
		const bool bHasValidCards = GroomAssetSupportsCards(GroomAsset);
		const bool bHasUsableStrands = GroomAssetHasUsableStrands(GroomAsset);
		if (!bHasValidCards && !bHasUsableStrands)
		{
			UE_LOG(LogSpaceMetaHuman, Warning,
				TEXT("[MetaHuman] Skipping degenerate groom with no valid Cards or Strands Role='%s' Name='%s' Asset='%s'"),
				*Role, *GSpec.Name, *GroomAsset->GetName());
			return false;
		}
		const int32 FirstCardsLod = FirstValidCardsLodIndex(GroomAsset);
		const bool bInitialUseCards = ResolveGroomUseCards(
			GSpec.bUseCards,
			bHasValidCards,
			EFaceLodTier::NearRigLogic,
			bHasUsableStrands);
		const int32 InitialForcedLod = ResolveGroomForcedLod(
			bInitialUseCards,
			FirstCardsLod,
			EFaceLodTier::NearRigLogic);

		FResidentHair::BeforeAttachment(GroomAsset);
		FResidentHair::BeforeAttachment(BindingAsset);
		UGroomComponent* GroomComp = NewObject<UGroomComponent>(Owner);
		if (BindingAsset)
		{
			GroomComp->SetupAttachment(GroomParent);
			GroomComp->AttachmentName = TEXT("head");
		}
		else
		{
			// Unbound MetaHuman grooms are authored in component space (Z ~ +165 cm above root).
			// Attaching to the live `head` socket with SourceHeadRef.Inverse() places the hair directly on
			// the character's scalp across Average & Heavyset CrowdSample silhouettes.
			static const FName HeadBoneName(TEXT("head"));
			const USkeletalMesh* RefMeshForInverse = SourceGroomAuthoringMesh ? SourceGroomAuthoringMesh : TargetMesh;
			FTransform HeadRefCS = FTransform::Identity;
			if (GroomParent && ComputeRefBoneComponentTransform(RefMeshForInverse, HeadBoneName, HeadRefCS))
			{
				GroomComp->SetupAttachment(GroomParent, HeadBoneName);
				GroomComp->SetRelativeTransform(HeadRefCS.Inverse());
			}
			else
			{
				GroomComp->SetupAttachment(GroomParent);
			}
			GroomComp->AttachmentName.Empty();
		}
		GroomComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		GroomComp->SetCanEverAffectNavigation(false);
		GroomComp->SetCullDistance(BodyMesh->LDMaxDrawDistance);
		GroomComp->SetBoundsScale(FMath::Max(BodyMesh->BoundsScale, 1.4f));
		GroomComp->ComponentTags.Add(HeadPartTag);
		if (!IsHeadHairGroom((GSpec.Name + TEXT("_") + GSpec.GroomPath).ToLower()))
		{
			GroomComp->ComponentTags.Add(TEXT("SpaceFacialHair"));
		}
		GroomComp->SetCastHiddenShadow(bHideHeadForFirstPerson);
		GroomComp->SetOwnerNoSee(bHideHeadForFirstPerson);
		GroomComp->SetHiddenInGame(bHideHeadForFirstPerson, false);
		GroomComp->bUseCards = bInitialUseCards;
		GroomComp->GroomAsset = GroomAsset;
		GroomComp->BindingAsset = BindingAsset;
		ApplyMaterialOverrides(GroomComp, GSpec.MaterialPaths);
		PrepareLighting(GroomComp);
		HangHair(GroomComp, Owner->GetActorUpVector());
		AskForHairShaders(*GroomComp);
		GroomComp->RegisterComponent();
		if (GroomComp->GroomAsset.Get() != GroomAsset || GroomComp->BindingAsset.Get() != BindingAsset)
		{
			GroomComp->SetGroomAsset(GroomAsset, BindingAsset, false);
		}
		GroomComp->SetForcedLOD(InitialForcedLod);
		ApplyMaterialOverrides(GroomComp, GSpec.MaterialPaths);
		GroomComp->UpdateComponentToWorld();
		GroomComp->MarkRenderStateDirty();
		OutExtraParts.Add(GroomComp);
		++AttachedGroomCount;

		const FVector RelLoc = GroomComp->GetRelativeLocation();
		int32 StrandsCurves = 0;
		bool bStrandsValid = false;
		FString CardsLodList;
		FString MeshesLodList;
		const TArray<FHairGroupPlatformData>& PlatformGroups = GroomAsset->GetHairGroupsPlatformData();
		if (!PlatformGroups.IsEmpty())
		{
			bStrandsValid = PlatformGroups[0].Strands.HasValidData();
			StrandsCurves = static_cast<int32>(PlatformGroups[0].Strands.BulkData.Header.CurveCount);
			for (int32 i = 0; i < PlatformGroups[0].Cards.LODs.Num(); ++i)
			{
				if (PlatformGroups[0].Cards.LODs[i].IsValid())
				{
					CardsLodList += FString::Printf(TEXT("%s%d"), CardsLodList.IsEmpty() ? TEXT("") : TEXT(","), i);
				}
			}
			for (int32 i = 0; i < PlatformGroups[0].Meshes.LODs.Num(); ++i)
			{
				if (PlatformGroups[0].Meshes.LODs[i].IsValid())
				{
					MeshesLodList += FString::Printf(TEXT("%s%d"), MeshesLodList.IsEmpty() ? TEXT("") : TEXT(","), i);
				}
			}
		}
		UE_LOG(LogSpaceMetaHuman, Display,
			TEXT("[MetaHuman] AttachedGroom Role='%s' Name='%s' Asset='%s' HasBinding=%d UseCards=%d HasValidCards=%d ForcedLOD=%d StrandsValid=%d Curves=%d CardsLODs=[%s] MeshesLODs=[%s] RelLoc=(%.1f,%.1f,%.1f) Mats=%d"),
			*Role,
			*GSpec.Name,
			*GroomAsset->GetName(),
			BindingAsset != nullptr ? 1 : 0,
			bInitialUseCards ? 1 : 0,
			bHasValidCards ? 1 : 0,
			InitialForcedLod,
			bStrandsValid ? 1 : 0,
			StrandsCurves,
			*CardsLodList,
			*MeshesLodList,
			RelLoc.X, RelLoc.Y, RelLoc.Z,
			GSpec.MaterialPaths.Num());
		return true;
	};

	bool bHasHeadHair = false;
	bool bHasEyebrows = false;
	bool bHasFacialHair = false;
	for (const FGroomSpec& GSpec : Assets->Grooms)
	{
		if (!BarelyThere(Assets, GSpec) && AttachGroomSpec(WithHairs(Assets, GSpec)))
		{
			const FString CombinedLower = (GSpec.Name + TEXT("_") + GSpec.GroomPath).ToLower();
			if (IsHeadHairGroom(CombinedLower))
			{
				bHasHeadHair = true;
			}
			else if (IsEyebrowGroom(CombinedLower))
			{
				bHasEyebrows = true;
			}
			else if (IsBeardGroom(CombinedLower) || IsMustacheGroom(CombinedLower))
			{
				bHasFacialHair = true;
			}
		}
	}

	// Zero-bald guarantee: eagerly populate shared hair/eyebrow/beard groom pools from cast.json roles
	// BEFORE checking !bHasHeadHair / !bHasEyebrows so CrowdSample characters spawned first never end up bald.
	if (!bHasHeadHair || !bHasEyebrows || (!Assets->bIsFemale && !bHasFacialHair))
	{
		EnsureSharedGroomPoolsPopulated();
	}
	VisitSharedGrooms(Role, Seed, Assets, bHasHeadHair, bHasEyebrows, bHasFacialHair, AttachGroomSpec);
	const double GroomMs = TimeMs();

	const auto AttachChaosClothPiece = [&](const FString& ClothPath, const TArray<FString>& MatPaths, const FName ZoneTag) -> bool
	{
		UChaosClothAssetBase* ClothAsset = LoadAssetSafe<UChaosClothAssetBase>(ClothPath);
		if (!ClothAsset)
		{
			return false;
		}
		UChaosClothComponent* ClothComp = NewObject<UChaosClothComponent>(Owner);
		ClothComp->SetupAttachment(BodyMesh);
		ClothComp->SetAsset(ClothAsset);
		ApplyMaterialOverrides(ClothComp, MatPaths);
		ClothComp->SetEnableSimulation(false);
		ClothComp->SetSimulatePhysics(false);
		ClothComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ClothComp->SetCanEverAffectNavigation(false);
		ClothComp->SetCullDistance(BodyMesh->LDMaxDrawDistance);
		ClothComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		ClothComp->bEnableUpdateRateOptimizations = false;
		ClothComp->SetBoundsScale(FMath::Max(BodyMesh->BoundsScale, 1.10f));
		ClothComp->SetLeaderPoseComponent(BodyMesh);
		if (ZoneTag != NAME_None)
		{
			ClothComp->ComponentTags.AddUnique(ZoneTag);
		}
		PrepareLighting(ClothComp);
		ClothComp->RegisterComponent();
		ClothComp->UpdateBounds();
		ClothComp->MarkRenderStateDirty();
		OutExtraParts.Add(ClothComp);
		return true;
	};

	// Validate full-body custom SkeletalMesh outfits before hiding BodyMesh under ExposedSkinComp:
	// a valid human full-body outfit has half-height BoxExtent.Z >= 30 cm (~75 cm typical). If an
	// FBX was ever exported at 0.01x meter scale (~0.75 cm), reject it cleanly and fall back to
	// CrowdSample ChaosCloth so an NPC NEVER renders as an empty masked-body hourglass!
	const auto AttachValidatedCustomUniform = [&](const FString& UniformPath) -> bool
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigUniform);
		static const TArray<FString> NoUniformMatOverrides;
		// Keep the resident jacket out of the scene until its fit, pose
		// source and bounds are known. The ordinary leader-pose proxy would
		// publish the raw FBX bounds, only to be replaced the same frame.
		USkeletalMeshComponent* UniformComp = AttachSkelPart(UniformPath, NoUniformMatOverrides, false, bStageResident);
		if (!UniformComp)
		{
			return false;
		}
		const USkeletalMesh* UniformAsset = UniformComp->GetSkeletalMeshAsset();
		const FBoxSphereBounds LocalBounds = UniformAsset ? UniformAsset->GetBounds() : FBoxSphereBounds(ForceInit);
		const double HalfZ = static_cast<double>(LocalBounds.BoxExtent.Z);
		if (!UniformAsset || !FMath::IsFinite(HalfZ) || HalfZ < 30.0)
		{
			UE_LOG(LogSpaceMetaHuman, Warning,
				TEXT("[MetaHuman] Rejecting degenerate CustomUniform '%s' (BoxExtent.Z=%.2f cm < 30 cm) for Role='%s' — falling back to CrowdOutfit!"),
				*UniformPath, HalfZ, *Role);
			OutExtraParts.Remove(UniformComp);
			UniformComp->DestroyComponent();
			return false;
		}
		UniformComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		UniformComp->bEnableUpdateRateOptimizations = false;
		UniformComp->SetBoundsScale(FMath::Max(BodyMesh->BoundsScale, 1.10f));
		// Clothing follows the same articulated skeleton and never moves
		// independently. Some older FBXs have a 100x root scale, which
		// expands a distant jacket to a 106 m VSM caster after retargeting.
		// Cull the whole garment with the animated body's live bounds.
		UniformComp->bUseAttachParentBound = true;
		UniformComp->ComponentTags.AddUnique(CustomUniformTag);
		// Drive custom Blender-authored SkeletalMesh uniforms via bind-pose-compensated delta transfer
		// (USpaceClothedBodyAnimInstance) instead of raw SetLeaderPoseComponent so any leaf-bone roll/axis
		// mismatch (e.g. ball_l/ball_r boot toes) cancels out identically with zero vertex spikes!
		if (!bStageResident) { UniformComp->SetLeaderPoseComponent(nullptr); }
		UniformComp->SetAnimInstanceClass(USpaceClothedBodyAnimInstance::StaticClass());
		UniformComp->AddTickPrerequisiteComponent(BodyMesh);
		if (bStageResident) { UniformComp->RegisterComponent(); }
		if (USpaceClothedBodyAnimInstance* UniformAnim = Cast<USpaceClothedBodyAnimInstance>(UniformComp->GetAnimInstance()))
		{
			UniformAnim->ParentBodyMesh = BodyMesh;
		}
		UniformComp->UpdateBounds();
		if (!bStageResident) { UniformComp->MarkRenderStateDirty(); }
		return true;
	};

	// Custom 341-bone real-armature Tier-3 MetaHuman Outfits (authored directly on UE 5.8 metahuman_base_skel):
	//   - officer / commander / admiral -> SKM_MH_NavalOfficer_Uniform (olive-grey double-breasted wool, rank pips, gloss boots)
	//   - smuggler / outlaw / captain   -> SKM_MH_Smuggler_Outfit (ivory tunic, charcoal spacer vest, navy crimson-striped trousers)
	static const FString NavalOfficerUniformPath(TEXT("/Game/MetaHumans/CustomOutfits/NavalOfficer/SKM_MH_NavalOfficer_Uniform.SKM_MH_NavalOfficer_Uniform"));
	static const FString NavalOfficerUniformPkg(TEXT("/Game/MetaHumans/CustomOutfits/NavalOfficer/SKM_MH_NavalOfficer_Uniform"));
	static const FString SmugglerOutfitPath(TEXT("/Game/MetaHumans/CustomOutfits/Smuggler/SKM_MH_Smuggler_Outfit.SKM_MH_Smuggler_Outfit"));
	static const FString SmugglerOutfitPkg(TEXT("/Game/MetaHumans/CustomOutfits/Smuggler/SKM_MH_Smuggler_Outfit"));

	const bool bIsNavalOfficerRole = IsFleetOfficer(Role);
	const bool bIsSmugglerRole = !bIsNavalOfficerRole && IsPacketCrew(Role);

	// Garments are fitted to a particular bind pose. An alias may select a
	// different build, so always look up the suit from the assembled mesh.
	bool bSealedSuit = false;
	{
		const FString Cut = DutyCut(BodyAsset->GetName(), Assets->bIsCrowdSample, Role, RegionHint, Seed);
		const FString Package = OrbitalPackage(Cut);
		if (!Cut.IsEmpty() && FPackageName::DoesPackageExist(Package))
		{
			bSealedSuit = AttachValidatedCustomUniform(Package + TEXT(".SKM_Orbital_") + Cut);
			UE_LOG(LogSpaceMetaHuman, Display, TEXT("[Orbital] Cut=%s Role=%s Seed=%d attached=%d"), *Cut, *Role, Seed, bSealedSuit);
		}
	}
	bool bAttachedCustomUniform = bSealedSuit;
	if (!bSealedSuit && bIsNavalOfficerRole && FPackageName::DoesPackageExist(NavalOfficerUniformPkg))
	{
		// Preserve authored olive-grey wool, enamel rank pips, brushed steel & gloss leather materials.
		bAttachedCustomUniform = AttachValidatedCustomUniform(NavalOfficerUniformPath);
	}
	else if (!bSealedSuit && bIsSmugglerRole && FPackageName::DoesPackageExist(SmugglerOutfitPkg))
	{
		// Preserve authored ivory tunic, charcoal vest, crimson-striped navy trousers & weathered boots.
		bAttachedCustomUniform = AttachValidatedCustomUniform(SmugglerOutfitPath);
	}

	// Dress EVERY hero MetaHuman out of UE 5.8's plain white DefaultGarment T-shirt + shorts (`MHC_*_Outfits`):
	// only keep native garments if a role actually carries a bespoke non-default outfit; otherwise dress in
	// full 3-piece CrowdSample outfits (Top + Bottom + Shoes) with USpaceClothedBodyAnimInstance skin masking.
	bool bHasBespokeNativeOutfit = false;
	for (const FOutfitSpec& OSpec : Assets->Outfits)
	{
		if (!OSpec.AssetPath.IsEmpty() && !IsDefaultUnderwearGarmentPath(OSpec.AssetPath))
		{
			bHasBespokeNativeOutfit = true;
			break;
		}
	}
	if (!bHasBespokeNativeOutfit)
	{
		for (const FString& GPath : Assets->GarmentPaths)
		{
			if (!GPath.IsEmpty() && !IsDefaultUnderwearGarmentPath(GPath))
			{
				bHasBespokeNativeOutfit = true;
				break;
			}
		}
	}
	const bool bUseCrowdOutfit = !bAttachedCustomUniform && (Assets->bIsCrowdSample || !bHasBespokeNativeOutfit);

	bool bAttachedCrowdOutfit = false;
	bool bClothedBodyMasked = false;
	if (bUseCrowdOutfit)
	{
		const ESpaceNpcArchetype Archetype = ResolveArchetypeForRole(Role, RegionHint);
		ESpaceCrowdBodyBuild OutfitBuild = Assets->BodyBuild;
		if (Assets->BodyPath.Contains(TEXT("Tall"), ESearchCase::IgnoreCase))
		{
			OutfitBuild = Assets->bIsFemale
				? ESpaceCrowdBodyBuild::FemaleMediumOverweight
				: ESpaceCrowdBodyBuild::MaleMediumOverweight;
		}
		const FSpaceCrowdOutfitTriplet CrowdOutfit = ResolveCrowdOutfitTriplet(
			Archetype,
			OutfitBuild,
			Seed,
			/*bRequirePackagesOnDisk=*/true);

		if (CrowdOutfit.HasCoreGarments())
		{
			TArray<FString> TopMats;
			if (!CrowdOutfit.TopMaterialPath.IsEmpty())
			{
				TopMats.Add(CrowdOutfit.TopMaterialPath);
			}
			TArray<FString> BottomMats;
			if (!CrowdOutfit.BottomMaterialPath.IsEmpty())
			{
				BottomMats.Add(CrowdOutfit.BottomMaterialPath);
			}
			TArray<FString> ShoesMats;
			if (!CrowdOutfit.ShoesMaterialPath.IsEmpty())
			{
				ShoesMats.Add(CrowdOutfit.ShoesMaterialPath);
			}
			const bool bTopOk = AttachChaosClothPiece(CrowdOutfit.TopClothPath, TopMats, CrowdTopTag);
			const bool bBottomOk = AttachChaosClothPiece(CrowdOutfit.BottomClothPath, BottomMats, CrowdBottomTag);
			if (!CrowdOutfit.ShoesClothPath.IsEmpty())
			{
				AttachChaosClothPiece(CrowdOutfit.ShoesClothPath, ShoesMats, CrowdShoesTag);
			}
			bAttachedCrowdOutfit = bTopOk && bBottomOk;
		}
		if (!bAttachedCrowdOutfit && HasCrowdContentMount())
		{
			UE_LOG(LogSpaceMetaHuman, Warning,
				TEXT("[MetaHuman] CrowdOutfit unavailable for Role='%s' Build=%d (Top='%s' Bottom='%s') — falling back to 341-bone clothed outfit (zero underwear)!"),
				*Role,
				static_cast<int32>(OutfitBuild),
				*CrowdOutfit.TopClothPath,
				*CrowdOutfit.BottomClothPath);
		}
	}

	// Hard zero-underwear guarantee: if ChaosCloth CrowdSample outfits weren't mounted/attached AND no custom
	// uniform was explicitly selected above, dress the MetaHuman in our on-disk 341-bone clothed SkeletalMesh
	// outfits (`SKM_MH_NavalOfficer_Uniform` for security/authority/dock roles, `SKM_MH_Smuggler_Outfit` for
	// pilots, mechanics, workers, traders, citizens) — NEVER fall back to white MHC_*_Outfits underwear!
	bool bAttachedFallbackClothedMesh = false;
	if (!bAttachedCrowdOutfit && !bAttachedCustomUniform)
	{
		const FString RoleLowerForUniform = Role.ToLower();
		const bool bPreferSecurityUniform =
			RoleLowerForUniform.Contains(TEXT("guard"))
			|| RoleLowerForUniform.Contains(TEXT("security"))
			|| RoleLowerForUniform.Contains(TEXT("watch"))
			|| RoleLowerForUniform.Contains(TEXT("marine"))
			|| RoleLowerForUniform.Contains(TEXT("trooper"))
			|| RoleLowerForUniform.Contains(TEXT("leader"))
			|| RoleLowerForUniform.Contains(TEXT("dock_master"));
		const FString& FallbackPath = (bPreferSecurityUniform && FPackageName::DoesPackageExist(NavalOfficerUniformPkg))
			? NavalOfficerUniformPath
			: (FPackageName::DoesPackageExist(SmugglerOutfitPkg) ? SmugglerOutfitPath : NavalOfficerUniformPath);
		const FString FallbackPkg = FPackageName::ObjectPathToPackageName(FallbackPath);
		if (FPackageName::DoesPackageExist(FallbackPkg))
		{
			bAttachedFallbackClothedMesh = AttachValidatedCustomUniform(FallbackPath);
		}
	}

	if (bAttachedCrowdOutfit || bAttachedCustomUniform || bAttachedFallbackClothedMesh)
	{
		// Zero-clipping under-cloth body masking:
		// Keep BodyMesh as the unscaled 1.0-scale skeleton & LeaderPose driver for Face and all
		// UChaosClothComponent / 341-bone SkeletalMesh garments, hide BodyMesh's un-culled naked skin
		// from rendering, and render a companion ExposedSkinComp driven by USpaceClothedBodyAnimInstance
		// which collapses covered legs/feet (0.5%) and shrinks covered torso/shoulders/upperarms & forearms
		// while preserving hands, wrists, fingers, and neck at exact 1.0x anatomical position/rotation.
		BodyMesh->SetRenderInMainPass(false);
		BodyMesh->SetRenderInDepthPass(false);
		BodyMesh->SetCastShadow(false);
		BodyMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

		// The sealed suit carries its own weighted gloves and neck seal.
		// Omit the second body entirely to avoid duplicate skin and bone work.
		if (!bSealedSuit)
		{
			USkeletalMeshComponent* ExposedSkinComp = NewObject<USkeletalMeshComponent>(Owner);
			ExposedSkinComp->SetupAttachment(BodyMesh);
			SkinWardrobe(ExposedSkinComp, BodyAsset);
			ExposedSkinComp->SetSkeletalMesh(BodyAsset);
			ApplyMaterialOverrides(ExposedSkinComp, Assets->BodyMaterials);
			ExposedSkinComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			ExposedSkinComp->SetCanEverAffectNavigation(false);
			ExposedSkinComp->SetCullDistance(BodyMesh->LDMaxDrawDistance);
			ExposedSkinComp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			ExposedSkinComp->bEnableUpdateRateOptimizations = false;
			ExposedSkinComp->SetBoundsScale(FMath::Max(BodyMesh->BoundsScale, 1.10f));
			ExposedSkinComp->SetCastShadow(true);
			ExposedSkinComp->ComponentTags.AddUnique(ClothedSkinBodyTag);
			if (!ExposedSkinComp->GetDisablePostProcessBlueprint())
			{
				ExposedSkinComp->ToggleDisablePostProcessBlueprint();
			}
			ExposedSkinComp->AddTickPrerequisiteComponent(BodyMesh);
			ExposedSkinComp->SetAnimInstanceClass(USpaceClothedBodyAnimInstance::StaticClass());
			PrepareLighting(ExposedSkinComp);
			ExposedSkinComp->RegisterComponent();
			if (USpaceClothedBodyAnimInstance* ClothedAnim = Cast<USpaceClothedBodyAnimInstance>(ExposedSkinComp->GetAnimInstance()))
			{
				ClothedAnim->ParentBodyMesh = BodyMesh;
			}
			ExposedSkinComp->TickAnimation(0.0f, false);
			ExposedSkinComp->RefreshBoneTransforms();
			if (bHideHeadForFirstPerson)
			{
				static const FName Neck01Bone(TEXT("neck_01"));
				if (ExposedSkinComp->GetBoneIndex(Neck01Bone) != INDEX_NONE)
				{
					ExposedSkinComp->HideBoneByName(Neck01Bone, PBO_None);
				}
			}
			OutExtraParts.Add(ExposedSkinComp);
		}
		bClothedBodyMasked = true;
	}

	// A missing face can leave hair bound directly to the body. Such a
	// binding requires a real mesh object, as does any visible skin.
	const bool bPoseOnly = bPoseOnlyCandidate && bClothedBodyMasked && FaceComp;
	if (bPoseOnlyCandidate && !bPoseOnly)
	{
		BodyMesh->SetCastHiddenShadow(false);
		BodyMesh->SetVisibility(true, false);
	}

	if (!bAttachedCrowdOutfit && !bAttachedCustomUniform && !bAttachedFallbackClothedMesh)
	{
		// Fallback: attach ONLY bespoke non-underwear native garments (never white DefaultGarment / MHC_*_Outfits).
		for (const FOutfitSpec& OSpec : Assets->Outfits)
		{
			if (!IsDefaultUnderwearGarmentPath(OSpec.AssetPath))
			{
				AttachChaosClothPiece(OSpec.AssetPath, OSpec.MaterialPaths, NAME_None);
			}
		}
	}

	static const TArray<FString> EmptyMats;
	for (const FString& HairPath : Assets->HairPaths)
	{
		AttachSkelPart(HairPath, EmptyMats, true);
	}
	if (!bAttachedCrowdOutfit && !bAttachedCustomUniform && !bAttachedFallbackClothedMesh)
	{
		for (const FString& GarmentPath : Assets->GarmentPaths)
		{
			if (!IsDefaultUnderwearGarmentPath(GarmentPath))
			{
				AttachSkelPart(GarmentPath, EmptyMats, false);
			}
		}
	}

	// Apply deterministic role-based outfit palette, subtle skin melanin/roughness, and hair diversity
	// so crowds sharing base MetaHuman DNA meshes never render as identical clones.
	const double WardrobeMs = TimeMs();
	FSpaceMetaHumanAppearanceSpec Appearance = ResolveAppearanceSpec(Role, Seed, RegionHint);
	HairByAge(Assets->FacePath, Seed, Appearance);
	Appearance.SkinTint = Shaded(Assets->FacePath, Appearance.SkinTint);
	Appearance.SkinTintMost = BrownNotOrange(Assets->FacePath).B > 1.f ? 2.f : 1.f;
	Appearance.SkinSeen = SkinSeen(Assets->FacePath, Appearance.SkinTint);
	Appearance.bFemale = Assets->bIsFemale;
	ApplyAppearanceOverrides(BodyMesh, OutExtraParts, Appearance);
	if (bResident)
	{
		SpacePortOptics::Fit(Owner, FaceComp, SpacePortOptics::Select(Role,Seed,Assets->bIsCrowdSample), OutExtraParts);
	}

	const double FinishMs = TimeMs();
	DeferredBody.Reset();
	if (bResident && bProfileSpawns)
	{
		UE_LOG(LogSpaceMetaHuman, Display, TEXT("[resident-spawn] %s seed=%d body=%.2f face=%.2f grooms=%.2f clothes=%.2f materials=%.2f commit=%.2f ms driver_mesh=%d"),
			*Role, Seed, BodyMs - StartMs, FaceMs - BodyMs, GroomMs - FaceMs, WardrobeMs - GroomMs,
			FinishMs - WardrobeMs, TimeMs() - FinishMs, int32(BodyMesh->GetMeshObject() != nullptr));
	}

	UE_LOG(LogSpaceMetaHuman, Display,
		TEXT("[MetaHuman] Applied Role='%s' Region='%s' Seed=%d Body='%s' CrowdSample=%d CustomUniform=%d CrowdOutfit=%d FallbackClothed=%d BodyMasked=%d Grooms=%d PoseOnly=%d BodyLODs=%d"),
		*Role,
		*RegionHint,
		Seed,
		*BodyAsset->GetName(),
		Assets->bIsCrowdSample ? 1 : 0,
		bAttachedCustomUniform ? 1 : 0,
		bAttachedCrowdOutfit ? 1 : 0,
		bAttachedFallbackClothedMesh ? 1 : 0,
		bClothedBodyMasked ? 1 : 0,
		AttachedGroomCount, bPoseOnly, BodyAsset->GetLODNum());

	return true;
}

UClass* SpaceMetaHuman::ResolveBodyAnimClass()
{
	// Only activate ABP_SpaceMetaHuman_Body when explicitly opted in via -UseMetaHumanBodyAnimBP
	// AND verified to contain a populated compiled AnimGraph (>= 2 AnimNode_* properties).
	// Empty AnimBP scaffolds otherwise evaluate to static reference A-pose and bypass USpaceAnimInstance.
	if (FParse::Param(FCommandLine::Get(), TEXT("UseMetaHumanBodyAnimBP"))
		&& FPackageName::DoesPackageExist(BodyAnimBpPackage))
	{
		const FString ClassPath = FString::Printf(TEXT("%s.ABP_SpaceMetaHuman_Body_C"), BodyAnimBpPackage);
		if (UClass* LoadedClass = StaticLoadClass(UAnimInstance::StaticClass(), nullptr, *ClassPath))
		{
			if (LoadedClass->IsChildOf(USpaceAnimInstance::StaticClass()) && HasPopulatedAnimGraph(LoadedClass))
			{
				return LoadedClass;
			}
		}
	}
	return USpaceAnimInstance::StaticClass();
}

UClass* SpaceMetaHuman::ResolveFaceAnimClass()
{
	// Optional AnimBP override when explicitly opted in via -UseMetaHumanFaceAnimBP and verified populated.
	if (FParse::Param(FCommandLine::Get(), TEXT("UseMetaHumanFaceAnimBP"))
		&& FPackageName::DoesPackageExist(FaceAnimBpPackage))
	{
		const FString ClassPath = FString::Printf(TEXT("%s.ABP_SpaceMetaHuman_Face_C"), FaceAnimBpPackage);
		if (UClass* LoadedClass = StaticLoadClass(UAnimInstance::StaticClass(), nullptr, *ClassPath))
		{
			if (HasPopulatedAnimGraph(LoadedClass))
			{
				return LoadedClass;
			}
		}
	}
	// Default live C++ RigLogic face driver (copies Body pose + feeds official CTRL_expressions_* DNA curves).
	return USpaceFaceAnimInstance::StaticClass();
}

USkeletalMeshComponent* SpaceMetaHuman::FindFaceComponent(AActor* Owner)
{
	if (!Owner)
	{
		return nullptr;
	}
	TInlineComponentArray<USkeletalMeshComponent*, 8> SkelComps;
	Owner->GetComponents<USkeletalMeshComponent>(SkelComps);
	for (USkeletalMeshComponent* Comp : SkelComps)
	{
		if (Comp && Comp->ComponentHasTag(FacePartTag))
		{
			return Comp;
		}
	}
	return nullptr;
}

SpaceMetaHuman::EFaceLodTier SpaceMetaHuman::EvaluateFaceLodTier(
	const float ViewerDistanceCm,
	const int32 ActiveNearFaceCount)
{
	if (!FMath::IsFinite(ViewerDistanceCm))
	{
		return EFaceLodTier::FarCards;
	}
	const float SafeDistCm = FMath::Max(ViewerDistanceCm, 0.0f);
	if (SafeDistCm < NearFaceLodMaxCm && ActiveNearFaceCount < MaxActiveNearFaceCount)
	{
		return EFaceLodTier::NearRigLogic;
	}
	if (SafeDistCm <= MidLodMaxCm)
	{
		return EFaceLodTier::MidLeaderPose;
	}
	return EFaceLodTier::FarCards;
}

SpaceMetaHuman::FRigLogicCurveFrame SpaceMetaHuman::EvaluateRigLogicDnaCurves(
	const FSpaceNpcAnimBridgeState& Bridge)
{
	const ESpaceNpcMood NpcMood = ToNpcMood(Bridge.Mood);
	const FSpaceNpcMoodCurves Base = FSpaceSmartObjectRegistry::GetMoodCurves(NpcMood);

	// Blend subtle live conversation weights from FSpaceConversationDirector while preserving
	// exact canonical mood signatures when FacialWeights are at default rest values.
	const float LiveSmile = FMath::Clamp(Bridge.FacialWeights.Smile, 0.0f, 1.0f);
	const float LiveBrowFurrow = FMath::Clamp(Bridge.FacialWeights.BrowFurrow, 0.0f, 1.0f);
	const float LiveJawTalk = Bridge.bIsSpeaking ? FMath::Clamp(Bridge.FacialWeights.JawTalk, 0.0f, 1.0f) : 0.0f;

	const float MouthPull = FMath::Clamp(
		LiveSmile > 0.0f ? FMath::Lerp(Base.MouthSmile, LiveSmile, 0.25f) : Base.MouthSmile,
		0.0f, 1.0f);
	const float MouthDepress = FMath::Clamp(Base.MouthFrown, 0.0f, 1.0f);
	const float BrowRaiseIn = FMath::Clamp(Base.BrowRaise + LiveJawTalk * 0.06f, 0.0f, 1.0f);
	const float BrowDown = FMath::Clamp(
		LiveBrowFurrow > 0.0f ? FMath::Lerp(Base.BrowFurrow, LiveBrowFurrow, 0.25f) : Base.BrowFurrow,
		0.0f, 1.0f);
	const float CheekRaise = FMath::Clamp(Base.EyeSquint, 0.0f, 1.0f);
	const float MouthPressU = FMath::Clamp(Base.JawClench * (1.0f - 0.35f * LiveJawTalk), 0.0f, 1.0f);
	const float EyeSquintInner = FMath::Clamp(CalibratedInnerSquint(Bridge.Mood), 0.0f, 1.0f);

	static const FName NameMouthCornerPullL(TEXT("CTRL_expressions_mouthCornerPullL"));
	static const FName NameMouthCornerPullR(TEXT("CTRL_expressions_mouthCornerPullR"));
	static const FName NameMouthCornerDepressL(TEXT("CTRL_expressions_mouthCornerDepressL"));
	static const FName NameMouthCornerDepressR(TEXT("CTRL_expressions_mouthCornerDepressR"));
	static const FName NameBrowRaiseInL(TEXT("CTRL_expressions_browRaiseInL"));
	static const FName NameBrowRaiseInR(TEXT("CTRL_expressions_browRaiseInR"));
	static const FName NameBrowDownL(TEXT("CTRL_expressions_browDownL"));
	static const FName NameBrowDownR(TEXT("CTRL_expressions_browDownR"));
	static const FName NameEyeCheekRaiseL(TEXT("CTRL_expressions_eyeCheekRaiseL"));
	static const FName NameEyeCheekRaiseR(TEXT("CTRL_expressions_eyeCheekRaiseR"));
	static const FName NameMouthPressU(TEXT("CTRL_expressions_mouthPressU"));
	static const FName NameEyeSquintInnerL(TEXT("CTRL_expressions_eyeSquintInnerL"));
	static const FName NameEyeSquintInnerR(TEXT("CTRL_expressions_eyeSquintInnerR"));

	FRigLogicCurveFrame OutFrame;
	OutFrame.Curves.Reserve(13);
	OutFrame.Curves.Add({NameMouthCornerPullL, MouthPull});
	OutFrame.Curves.Add({NameMouthCornerPullR, MouthPull});
	OutFrame.Curves.Add({NameMouthCornerDepressL, MouthDepress});
	OutFrame.Curves.Add({NameMouthCornerDepressR, MouthDepress});
	OutFrame.Curves.Add({NameBrowRaiseInL, BrowRaiseIn});
	OutFrame.Curves.Add({NameBrowRaiseInR, BrowRaiseIn});
	OutFrame.Curves.Add({NameBrowDownL, BrowDown});
	OutFrame.Curves.Add({NameBrowDownR, BrowDown});
	OutFrame.Curves.Add({NameEyeCheekRaiseL, CheekRaise});
	OutFrame.Curves.Add({NameEyeCheekRaiseR, CheekRaise});
	OutFrame.Curves.Add({NameMouthPressU, MouthPressU});
	OutFrame.Curves.Add({NameEyeSquintInnerL, EyeSquintInner});
	OutFrame.Curves.Add({NameEyeSquintInnerR, EyeSquintInner});
	return OutFrame;
}

ESpaceNpcArchetype SpaceMetaHuman::ResolveArchetypeForRole(const FString& Role, const FString& RegionHint)
{
	const FString Key = Role.ToLower();
	const FString Region = RegionHint.ToLower();

	// 1. Security / Concord Guard & Arden Defense
	if (Key.Contains(TEXT("guard")) || Key.Contains(TEXT("officer")) || Key.Contains(TEXT("marine"))
		|| Key.Contains(TEXT("trooper")) || Key.Contains(TEXT("commander")) || Key.Contains(TEXT("security"))
		|| Key.Contains(TEXT("watch")) || Key.Contains(TEXT("citadel")) || Key.Contains(TEXT("gunner")))
	{
		return ESpaceNpcArchetype::SecurityConcordGuard;
	}

	// 2. Outlaw / Mercenary / Raider / Smuggler
	if (Key.Contains(TEXT("raider")) || Key.Contains(TEXT("smuggler")) || Key.Contains(TEXT("outlaw"))
		|| Key.Contains(TEXT("mercenary")) || Key.Contains(TEXT("pirate")) || Key.Contains(TEXT("boarder"))
		|| Key.Contains(TEXT("bounty")))
	{
		return ESpaceNpcArchetype::OutlawMercenary;
	}

	// 3. Starport Pilot / Flight Ops
	if (Key.Contains(TEXT("pilot")) || Key.Contains(TEXT("flight")) || Key.Contains(TEXT("shuttle"))
		|| Key.Contains(TEXT("captain")) || Key.Contains(TEXT("navigator")) || Key.Contains(TEXT("scout")))
	{
		return ESpaceNpcArchetype::StarportPilot;
	}

	// 4. Mechanic / Engineer / Industrial Rig
	if (Key.Contains(TEXT("mechanic")) || Key.Contains(TEXT("engineer")) || Key.Contains(TEXT("dock"))
		|| Key.Contains(TEXT("cargo")) || Key.Contains(TEXT("miner")) || Key.Contains(TEXT("refinery"))
		|| Key.Contains(TEXT("tech")) || Key.Contains(TEXT("worker")) || Key.Contains(TEXT("hand"))
		|| Key.Contains(TEXT("surveyor")) || Key.Contains(TEXT("deck_crew")) || Key.Contains(TEXT("crew")))
	{
		return ESpaceNpcArchetype::MechanicEngineer;
	}

	// 5. High-Society Dignitary / Senate / Executive
	if (Key.Contains(TEXT("senate")) || Key.Contains(TEXT("dignitary")) || Key.Contains(TEXT("noble"))
		|| Key.Contains(TEXT("executive")) || Key.Contains(TEXT("senator")) || Key.Contains(TEXT("leader"))
		|| Key.Contains(TEXT("lounge_guest")))
	{
		return ESpaceNpcArchetype::HighSocietyDignitary;
	}

	// 6. Merchant / Vendor / Trader / Bartender
	if (Key.Contains(TEXT("merchant")) || Key.Contains(TEXT("trader")) || Key.Contains(TEXT("vendor"))
		|| Key.Contains(TEXT("shopkeeper")) || Key.Contains(TEXT("bartender")) || Key.Contains(TEXT("barkeep"))
		|| Key.Contains(TEXT("bazaar")))
	{
		return ESpaceNpcArchetype::MerchantVendor;
	}

	// 7. Mos Karran Desert Local / Colonist / Frontier Nomad
	if (Key.Contains(TEXT("mos_karran")) || Key.Contains(TEXT("desert")) || Key.Contains(TEXT("nomad"))
		|| Key.Contains(TEXT("colonist")) || Key.Contains(TEXT("farmer")) || Key.Contains(TEXT("grower"))
		|| Region.Contains(TEXT("karran")) || Region.Contains(TEXT("desert")) || Region.Contains(TEXT("kharis")))
	{
		return ESpaceNpcArchetype::MosKarranDesertLocal;
	}

	// 8. Default: Cosmopolitan Civilian Commuter (Port Meridian residents, commuters, cafe patrons, medics, travellers)
	return ESpaceNpcArchetype::CivilianCommuter;
}

const TCHAR* SpaceMetaHuman::ArchetypeName(const ESpaceNpcArchetype Archetype)
{
	switch (Archetype)
	{
	case ESpaceNpcArchetype::SecurityConcordGuard: return TEXT("SecurityConcordGuard");
	case ESpaceNpcArchetype::StarportPilot:        return TEXT("StarportPilot");
	case ESpaceNpcArchetype::MechanicEngineer:     return TEXT("MechanicEngineer");
	case ESpaceNpcArchetype::MerchantVendor:       return TEXT("MerchantVendor");
	case ESpaceNpcArchetype::CivilianCommuter:     return TEXT("CivilianCommuter");
	case ESpaceNpcArchetype::MosKarranDesertLocal: return TEXT("MosKarranDesertLocal");
	case ESpaceNpcArchetype::HighSocietyDignitary: return TEXT("HighSocietyDignitary");
	case ESpaceNpcArchetype::OutlawMercenary:      return TEXT("OutlawMercenary");
	default:                                       return TEXT("CivilianCommuter");
	}
}

FSpaceMetaHumanAppearanceSpec SpaceMetaHuman::ResolveAppearanceSpecForArchetype(
	const ESpaceNpcArchetype Archetype,
	const int32 Seed)
{
	FSpaceMetaHumanAppearanceSpec Spec;
	Spec.Archetype = Archetype;
	Spec.Seed = Seed;

	const uint32 RawSeed = static_cast<uint32>(Seed);
	const uint32 ArchTag = static_cast<uint32>(Archetype) * 0x9E3779B1u;
	const uint32 MixedSeed = (RawSeed == 0u) ? 0u : MixAppearanceHash(RawSeed ^ ArchTag);

	const FArchetypeSwatch* Table = GetArchetypeSwatchTable(Archetype);
	const int32 BaseVariant = static_cast<int32>((RawSeed == 0u) ? 0u : (RawSeed % static_cast<uint32>(SwatchesPerArchetype)));
	Spec.VariantIndex = BaseVariant;

	const FArchetypeSwatch& PrimarySwatch = Table[BaseVariant];

	// Civilian, Merchant, Desert Local, and Outlaw archetypes cross-mix jacket/legs across the same
	// harmonious archetype bank for Seed >= SwatchesPerArchetype so 20+ crowd NPCs never repeat twins.
	// Uniformed archetypes (SecurityConcordGuard, StarportPilot, HighSocietyDignitary) keep cohesive sets
	// with subtler tonal/accent shifts.
	const bool bWideCombinatorialMix =
		Archetype == ESpaceNpcArchetype::CivilianCommuter
		|| Archetype == ESpaceNpcArchetype::MosKarranDesertLocal
		|| Archetype == ESpaceNpcArchetype::MerchantVendor
		|| Archetype == ESpaceNpcArchetype::OutlawMercenary
		|| Archetype == ESpaceNpcArchetype::MechanicEngineer;

	const int32 JacketVariant = (bWideCombinatorialMix && RawSeed >= static_cast<uint32>(SwatchesPerArchetype))
		? static_cast<int32>(MixAppearanceHash(MixedSeed ^ 0x13579BDFu) % static_cast<uint32>(SwatchesPerArchetype))
		: BaseVariant;
	const int32 LegsVariant = (bWideCombinatorialMix && RawSeed >= static_cast<uint32>(SwatchesPerArchetype))
		? static_cast<int32>(MixAppearanceHash(MixedSeed ^ 0x2468ACE1u) % static_cast<uint32>(SwatchesPerArchetype))
		: BaseVariant;

	const float HueJitter = bWideCombinatorialMix ? 14.0f : 6.0f;
	const float SatJitter = bWideCombinatorialMix ? 0.09f : 0.04f;
	const float ValJitter = bWideCombinatorialMix ? 0.07f : 0.04f;

	Spec.TorsoColor = JitterPbrColor(PrimarySwatch.Torso, MixedSeed, 1u, HueJitter, SatJitter, ValJitter);
	Spec.JacketColor = JitterPbrColor(Table[JacketVariant].Jacket, MixedSeed, 2u, HueJitter, SatJitter, ValJitter);
	Spec.LegsColor = JitterPbrColor(Table[LegsVariant].Legs, MixedSeed, 3u, HueJitter * 0.6f, SatJitter * 0.6f, ValJitter * 0.6f);
	Spec.BootsColor = JitterPbrColor(PrimarySwatch.Boots, MixedSeed, 4u, 4.0f, 0.03f, 0.025f);
	Spec.TrimAccentColor = JitterPbrColor(PrimarySwatch.TrimAccent, MixedSeed, 5u, HueJitter * 0.7f, 0.06f, 0.05f);

	// Surface roughness & wear variation
	const float WearDelta = (RawSeed == 0u) ? 0.0f : (HashSigned(MixedSeed, 6u) * 0.14f);
	const float RoughDelta = (RawSeed == 0u) ? 0.0f : (HashSigned(MixedSeed, 7u) * 0.05f);
	Spec.OutfitWearAmount = FMath::Clamp(PrimarySwatch.BaseWear + WearDelta, 0.0f, 0.92f);
	Spec.OutfitRoughnessOffset = FMath::Clamp(PrimarySwatch.BaseRoughnessOffset + RoughDelta, -0.12f, 0.12f);
	Spec.bPreferHelmetOrHeadgear = PrimarySwatch.bPreferHelmet;

	// Subtle natural human skin melanin, warmth & roughness variation (preserves photorealistic SSS)
	const float SunWeatherBias =
		(Archetype == ESpaceNpcArchetype::MosKarranDesertLocal || Archetype == ESpaceNpcArchetype::OutlawMercenary)
			? 0.025f
			: (Archetype == ESpaceNpcArchetype::HighSocietyDignitary ? -0.02f : 0.0f);
	if (RawSeed == 0u)
	{
		Spec.SkinMelaninShift = 0.0f;
		Spec.SkinRednessOffset = 0.0f;
		Spec.SkinRoughnessOffset = FMath::Clamp(SunWeatherBias, -0.08f, 0.08f);
		Spec.SkinTint = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
	}
	else
	{
		Spec.SkinMelaninShift = HashSigned(MixedSeed, 10u) * 0.12f;
		Spec.SkinRednessOffset = HashSigned(MixedSeed, 11u) * 0.045f;
		Spec.SkinRoughnessOffset = FMath::Clamp(SunWeatherBias + HashSigned(MixedSeed, 12u) * 0.05f, -0.08f, 0.08f);
		// Natural melanin darkening lowers blue slightly faster than red, keeping warm organic undertones.
		const float ValueScale = 1.0f - Spec.SkinMelaninShift * 0.85f;
		const float WarmR = FMath::Clamp(ValueScale * (1.0f + Spec.SkinRednessOffset * 0.70f), 0.86f, 1.12f);
		const float WarmG = FMath::Clamp(ValueScale * (1.0f - Spec.SkinRednessOffset * 0.15f), 0.85f, 1.11f);
		const float WarmB = FMath::Clamp(ValueScale * (1.0f - Spec.SkinRednessOffset * 0.55f - Spec.SkinMelaninShift * 0.12f), 0.84f, 1.10f);
		Spec.SkinTint = FLinearColor(WarmR, WarmG, WarmB, 1.0f);
	}

	// Natural hair melanin, redness, greying & roughness diversity
	const FHairTonePreset& HairPreset = PickHairPreset(MixedSeed);
	const float HairMelJitter = (RawSeed == 0u) ? 0.0f : (HashSigned(MixedSeed, 20u) * 0.07f);
	const float HairRedJitter = (RawSeed == 0u) ? 0.0f : (HashSigned(MixedSeed, 21u) * 0.05f);
	const float HairRoughJitter = (RawSeed == 0u) ? 0.0f : (HashSigned(MixedSeed, 22u) * 0.05f);
	Spec.HairMelanin = FMath::Clamp(HairPreset.Melanin + HairMelJitter, 0.05f, 0.95f);
	Spec.HairRedness = FMath::Clamp(HairPreset.Redness + HairRedJitter, 0.0f, 0.85f);
	Spec.HairRoughness = FMath::Clamp(HairPreset.Roughness + HairRoughJitter, 0.22f, 0.62f);
	Spec.HairGreyAmount = FMath::Clamp(HairPreset.GreyAmount, 0.0f, 0.85f);
	Spec.HairTint = JitterPbrColor(HairPreset.Tint, MixedSeed, 23u, 6.0f, 0.04f, 0.04f);

	// Subtle organic height variation [0.95, 1.05]
	Spec.BodyHeightScale = (RawSeed == 0u)
		? 1.0f
		: FMath::Clamp(1.0f + HashSigned(MixedSeed, 30u) * 0.05f, 0.95f, 1.05f);

	return Spec;
}

FSpaceMetaHumanAppearanceSpec SpaceMetaHuman::ResolveAppearanceSpec(
	const FString& Role,
	const int32 Seed,
	const FString& RegionHint)
{
	const ESpaceNpcArchetype Archetype = ResolveArchetypeForRole(Role, RegionHint);
	return ResolveAppearanceSpecForArchetype(Archetype, Seed);
}

/** Hair-coloured roots on the skin under loose hair, so a parting does not show bare forehead up to the crown. */
static void ShadeScalp(const TArray<USceneComponent*>& Parts, const FLinearColor& Hair)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorScalp"));
	static const TCHAR* Path = TEXT("/Game/Materials/Characters/M_ScalpShade");
	static const bool bCooked = FPackageName::DoesPackageExist(Path);
	if (bPrior || !bCooked) { return; }
	USkeletalMeshComponent* Face = nullptr;
	bool bLoose = false;
	for (USceneComponent* Part : Parts)
	{
		if (Part && Part->ComponentHasTag(FacePartTag)) { Face = Cast<USkeletalMeshComponent>(Part); }
		if (const auto* Groom = Cast<UGroomComponent>(Part); Groom && Groom->GroomAsset)
		{
			// (Braids and rows are parted on purpose: there the skin between them is right.)
			const FString Style = Groom->GroomAsset->GetPathName().ToLower();
			bLoose |= IsHeadHairGroom(Style) && !Style.Contains(TEXT("braid")) && !Style.Contains(TEXT("cornrow"));
		}
	}
	const USkeletalMesh* Head = Face ? Face->GetSkeletalMeshAsset() : nullptr;
	if (!Head) { return; }
	if (!bLoose) { Face->SetOverlayMaterial(nullptr); return; }
	const FReferenceSkeleton& Bones = Head->GetRefSkeleton();
	const auto At = [&Bones](const TCHAR* Name, FVector& Out)
	{
		int32 Bone = Bones.FindBoneIndex(Name);
		if (Bone == INDEX_NONE) { return false; }
		FTransform Sum = FTransform::Identity;
		for (; Bone != INDEX_NONE; Bone = Bones.GetParentIndex(Bone)) { Sum = Sum*Bones.GetRefBonePose()[Bone]; }
		Out = Sum.GetLocation();
		return true;
	};
	FVector Front, Over, Nape;
	if (!At(TEXT("FACIAL_C_Hair1"), Front) || !At(TEXT("FACIAL_L_HairC4"), Over) || !At(TEXT("FACIAL_C_NeckBackA"), Nape)) { return; }
	UMaterialInterface* Shade = LoadObject<UMaterialInterface>(nullptr, *(FString(Path)+TEXT(".M_ScalpShade")));
	UMaterialInstanceDynamic* Roots = Shade ? UMaterialInstanceDynamic::Create(Shade, Face) : nullptr;
	if (!Roots) { return; }
	Roots->SetVectorParameterValue(TEXT("Front"), FLinearColor(Front));
	Roots->SetVectorParameterValue(TEXT("Over"), FLinearColor(FVector(FMath::Abs(Over.X), Over.Y, Over.Z)));
	Roots->SetVectorParameterValue(TEXT("Nape"), FLinearColor(Nape));
	// It multiplies lit skin. What shows between hairs lies in their shade, so it is darker than the hair and less
	// coloured: at the hair's own colour a hard lamp made a bright cap of it.
	const float Grey = Hair.GetLuminance();
	const auto OnSkin = [Grey](const float C) { return FMath::Clamp(.55f*FMath::Lerp(C, Grey, .45f), .012f, .40f); };
	Roots->SetVectorParameterValue(TEXT("Tint"), FLinearColor(OnSkin(Hair.R), OnSkin(Hair.G), OnSkin(Hair.B)));
	Face->SetOverlayMaterial(Roots);
	Face->SetOverlayMaterialMaxDrawDistance(900.f);
}

/**
 * The colour of the iris. All heads of the crowd share one pair of eyes, painted a light hazel, on the darkest skin too. Dark skin
 * goes with dark brown, fair skin with anything from brown to grey green. -PriorIrisTint gives everybody the same again.
 */
static FLinearColor IrisTint(const FSpaceMetaHumanAppearanceSpec& Spec)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorIrisTint"));
	const float Skin = Spec.SkinSeen.GetLuminance();
	if (bPrior || Skin <= 0.f) { return FLinearColor::White; }
	const uint32 Roll = MixAppearanceHash(uint32(Spec.Seed) ^ 0x1B15C010u) % 100u;
	const FLinearColor Dark(.58f, .40f, .50f), Brown(.76f, .56f, .60f), Green(.60f, 1.f, 2.4f);
	if (Skin < .11f) { return Roll < 80u ? Dark : Brown; }
	if (Skin < .19f) { return Roll < 40u ? Dark : Roll < 82u ? Brown : FLinearColor::White; }
	return Roll < 38u ? Brown : Roll < 72u ? Green : FLinearColor::White;
}

// Every head came with an empty mask on the cards of its lashes, so nobody had any. (The masks are copied by import_hair_styles.py.)
static bool GiveLashes(UMeshComponent& Face, const int32 Slot, UMaterialInterface& Now, const FSpaceMetaHumanAppearanceSpec& Spec)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLashes"));
	const FName Mask(TEXT("Texture"));
	UTexture* Worn = nullptr;
	if (bPrior || !Now.GetTextureParameterValue(FMaterialParameterInfo(Mask), Worn) || !Worn) { return false; }
	// Darker than the hair on the head, as they are: brown on fair people, nearly black on everybody else.
	const auto Coloured = [&Spec](UMaterialInstanceDynamic& Paint)
	{
		Paint.SetScalarParameterValue(TEXT("HairMelanin"), FMath::GetMappedRangeValueClamped(FVector2f(.03f, .30f), FVector2f(.99f, .95f), HairPigment(Spec.HairTint).GetLuminance()));
		Paint.SetScalarParameterValue(TEXT("HairRedness"), .03f); // (in the sun they were ginger, the lower ones to the last)
	};
	if (!Worn->GetName().Contains(TEXT("Black")))
	{
		// (Lashes of their own: only the colour.)
		UMaterialInstanceDynamic* Own = Cast<UMaterialInstanceDynamic>(&Now);
		if (!Own) { Own = Face.CreateDynamicMaterialInstance(Slot, &Now); }
		if (Own) { Coloured(*Own); }
		return Own != nullptr;
	}
	static const TCHAR* const Men[] = {TEXT("S_Sparse"), TEXT("S_Thin")};
	static const TCHAR* const Women[] = {TEXT("S_Fine"), TEXT("S_Thin"), TEXT("L_SlightCurl")};
	const uint32 Roll = MixAppearanceHash(uint32(Spec.Seed) ^ 0x1A54E500u);
	const TCHAR* Style = Spec.bFemale ? Women[Roll % static_cast<uint32>(UE_ARRAY_COUNT(Women))] : Men[Roll % static_cast<uint32>(UE_ARRAY_COUNT(Men))];
	const FString Name = FString(TEXT("T_Eyelashes_"))+Style+TEXT("_Coverage"), Folder = TEXT("/Game/MetaHumans/MHC_crown/Lashes/");
	// (Those that come with the heads reach almost to the brow. Ours are a third shorter: Tools/assets/lash_masks.py.)
	UTexture* Lashes = LoadAssetSafe<UTexture>(Folder+(Spec.bFemale ? TEXT("T_Lashes_Full.T_Lashes_Full") : TEXT("T_Lashes_Plain.T_Lashes_Plain")));
	if (!Lashes) { Lashes = LoadAssetSafe<UTexture>(Folder+Name+TEXT(".")+Name); }
	if (!Lashes) { return false; }
	UMaterialInstanceDynamic* Paint = Cast<UMaterialInstanceDynamic>(&Now);
	if (!Paint) { Paint = Face.CreateDynamicMaterialInstance(Slot, &Now); }
	if (!Paint) { return false; }
	Paint->SetTextureParameterValue(Mask, Lashes);
	Paint->SetScalarParameterValue(TEXT("Opacity"), 1.f);
	Paint->SetScalarParameterValue(TEXT("OpacityRT"), 1.f);
	Coloured(*Paint);
	static int32 Told = 0;
	if (++Told <= 4) { UE_LOG(LogSpaceMetaHuman, Display, TEXT("[lashes] %s on slot %d of %s"), Style, Slot, *Face.GetName()); }
	return true;
}

int32 SpaceMetaHuman::ApplyAppearanceOverrides(
	USkeletalMeshComponent* BodyMesh,
	const TArray<USceneComponent*>& ExtraParts,
	const FSpaceMetaHumanAppearanceSpec& Spec)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRigColour);
	int32 AppliedDynMatCount = 0;
	static const bool bPriorLight = FParse::Param(FCommandLine::Get(), TEXT("LegacyPortrait"));
	static const bool bDermis = !bPriorLight && !FParse::Param(FCommandLine::Get(),TEXT("PriorSkin"));
	static const bool bBoundedEyes = !bPriorLight && !FParse::Param(FCommandLine::Get(),TEXT("PriorPupils"));
	static const bool bMapIris = !bPriorLight && !FParse::Param(FCommandLine::Get(),TEXT("PriorCornea"));
	static const float IrisExposure = []()
	{
		float Ev = FParse::Param(FCommandLine::Get(), TEXT("PriorIris")) ? 0.f : (bMapIris ? 1.31f : .84f);
		FParse::Value(FCommandLine::Get(),TEXT("PilotIrisEV="),Ev);
		return Ev;
	}();

	const auto ApplyToMeshComponent = [&](
		UMeshComponent* MeshComp,
		const bool bIsFaceComp,
		const bool bIsGroomOrHairComp,
		const bool bIsGarmentComp)
	{
		if (!MeshComp)
		{
			return;
		}
		const int32 NumMats = MeshComp->GetNumMaterials();
		if (NumMats <= 0)
		{
			return;
		}
		const TArray<FName> SlotNames = MeshComp->GetMaterialSlotNames();

		for (int32 SlotIdx = 0; SlotIdx < NumMats; ++SlotIdx)
		{
			UMaterialInterface* BaseMat = MeshComp->GetMaterial(SlotIdx);
			if (!BaseMat)
			{
				continue;
			}
			const FString LowerSlot = SlotNames.IsValidIndex(SlotIdx)
				? SlotNames[SlotIdx].ToString().ToLower()
				: FString();
			const FString LowerMat = BaseMat->GetName().ToLower();

			EGarmentSlotZone Zone = ClassifyMaterialSlot(
				LowerSlot,
				LowerMat,
				bIsFaceComp,
				bIsGroomOrHairComp,
				bIsGarmentComp,
				SlotIdx);
			if (bIsGarmentComp && Zone != EGarmentSlotZone::SkipOcularOrOral)
			{
				if (MeshComp->ComponentHasTag(CrowdShoesTag))
				{
					Zone = EGarmentSlotZone::Boots;
				}
				else if (MeshComp->ComponentHasTag(CrowdBottomTag))
				{
					Zone = EGarmentSlotZone::Legs;
				}
				else if (MeshComp->ComponentHasTag(CrowdTopTag))
				{
					Zone = (SlotIdx == 0) ? EGarmentSlotZone::Torso : EGarmentSlotZone::Jacket;
				}
			}

			if (Zone == EGarmentSlotZone::SkipOcularOrOral)
			{
				// Locate the two authored eyeballs by the parameters on the
				// material. Tear line, occlusion, teeth and gums share this
				// classification but must retain their original materials.
				static const bool bEyes = !FParse::Param(FCommandLine::Get(), TEXT("NoEyeLight"));
				if (bIsFaceComp && (LowerSlot+LowerMat).Contains(TEXT("lash")))
				{
					AppliedDynMatCount += GiveLashes(*MeshComp, SlotIdx, *BaseMat, Spec) ? 1 : 0;
					continue;
				}
				if (!bIsFaceComp || !bEyes) { continue; }
				UMaterialInstanceDynamic* Eye = Cast<UMaterialInstanceDynamic>(BaseMat);
				const UMaterialInterface* Authored = Eye ? Eye->Parent.Get() : BaseMat;
				const FName Iris(TEXT("Iris Color Multiply"));
				FLinearColor Tone;
				if (!Authored || !Authored->GetVectorParameterValue(FMaterialParameterInfo(Iris), Tone)) { continue; }
				if (!Eye) { Eye = MeshComp->CreateDynamicMaterialInstance(SlotIdx, BaseMat); }
				if (!Eye) { continue; }
				const bool bPilot = Authored->GetOutermost()->GetName().Contains(TEXT("/MHC_pilot/"));
				const float Shoulder = bMapIris ? SpacePortraits::IrisShoulder(Tone.GetLuminance()) : 1.f;
				const float Value = Shoulder * SpacePortraits::IrisGain(bPilot,HashSigned(uint32(Spec.Seed), 66u), bPriorLight ? 0.f : IrisExposure);
				const float Warmth = Shoulder * .061f * HashSigned(uint32(Spec.Seed), 67u);
				const FLinearColor Own = Authored->GetOutermost()->GetName().Contains(TEXT("MetaHumanCrowd")) ? IrisTint(Spec) : FLinearColor::White;
				// The painted irises hold next to no blue: 80 to 90 % saturated in the sun, amber glass in every second face. -PriorAmberEyes.
				static const bool bAmber = FParse::Param(FCommandLine::Get(), TEXT("PriorAmberEyes"));
				const FLinearColor Horn = bAmber || bPilot ? FLinearColor::White : FLinearColor(.95f, 1.22f, 4.f);
				Eye->SetVectorParameterValue(Iris, Tone * Own * Horn * FLinearColor(Value+Warmth, Value, Value-Warmth, 1.f));
				float Gloss = -1.f, Pupil = -1.f;
				const FName Cornea(TEXT("Cornea Roughness"));
				if (Authored->GetScalarParameterValue(FMaterialParameterInfo(Cornea), Gloss) &&
					Gloss > .075f && Gloss < .45f)
				{
					Eye->SetScalarParameterValue(Cornea, FMath::Max(.075f, Gloss * .86f));
				}
				if (Authored->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Pupil Dilation")), Pupil) &&
					Pupil >= .3f && Pupil <= 1.55f && bBoundedEyes)
				{
					Eye->SetScalarParameterValue(TEXT("Pupil Dilation"), SpacePortraits::PupilControl(Pupil,1.));
				}
				static int32 EyeSamples = 0;
				if (++EyeSamples <= 4)
				{
					UE_LOG(LogSpaceMetaHuman, Display, TEXT("[eye] %s iris %.3f %.3f %.3f roughness %.3f pupil %.3f gain=%.2f pilot=%d"),
						*Authored->GetName(), Tone.R, Tone.G, Tone.B, Gloss, Pupil, Value, int32(bPilot));
				}
				++AppliedDynMatCount;
				continue;
			}

			if (bIsFaceComp && Zone == EGarmentSlotZone::Skin) { BaseMat = CloseSkin(BaseMat); }
			UMaterialInstanceDynamic* DynMat = Cast<UMaterialInstanceDynamic>(BaseMat);
			if (!DynMat)
			{
				DynMat = MeshComp->CreateDynamicMaterialInstance(SlotIdx, BaseMat);
			}
			if (!DynMat)
			{
				continue;
			}

			if (Zone == EGarmentSlotZone::Skin)
			{
				if (bIsFaceComp) { FaceScans::Apply(DynMat); AgeSkin(DynMat); CalmBlankExpressions(DynMat); }
				// -PoreGain=<x>: how deep the pores are, to compare. One is as Epic has them.
				static const float PoreGain = [] { float X = 1.f; FParse::Value(FCommandLine::Get(), TEXT("PoreGain="), X); return X; }();
				if (bIsFaceComp && PoreGain != 1.f && DynMat->Parent) { ScaleScalarIfParamExists(DynMat->Parent, DynMat, TEXT("Micro Skin Normal Strength"), PoreGain); }
				if (bIsFaceComp && bDermis && DynMat->Parent)
				{
					// The assembled head retains post-bake controls. Always
					// read its parent so streaming and wardrobe changes are
					// idempotent, including the material swaps between LODs.
					const auto* Parent = DynMat->Parent.Get();
					const float Shift = SpacePortraits::SkinRoughness(Spec.SkinRoughnessOffset);
					const bool bRough = ShiftScalarIfParamExists(Parent,DynMat,
						TEXT("Roughness Global Offset Post-Bake"),Shift,-.25f,.35f);
					const bool bShine = ShiftScalarIfParamExists(Parent,DynMat,
						TEXT("Specular Global Offset Post-Bake"),-.023f,-.28f,.24f);
					const bool bDetail = ShiftScalarIfParamExists(Parent,DynMat,
						TEXT("Normal Global Strength Post-Bake"),.075f,0.f,1.6f);
					static int32 Seen = 0;
					if (++Seen<=8)
					{
						UE_LOG(LogSpaceMetaHuman,Display,TEXT("[dermis] %s rough=%d spec=%d normal=%d offset=%.4f"),
							*Parent->GetName(),int32(bRough),int32(bShine),int32(bDetail),Shift);
					}
				}
				// Subtle natural skin melanin, warmth & roughness modulation (preserves photorealistic MetaHuman skin).
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Melanin")), Spec.SkinMelaninShift, 0.04f, 0.96f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("SkinMelanin")), Spec.SkinMelaninShift, 0.04f, 0.96f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Redness")), Spec.SkinRednessOffset, 0.05f, 0.90f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("SkinRedness")), Spec.SkinRednessOffset, 0.05f, 0.90f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("RoughnessOffset")), Spec.SkinRoughnessOffset, -0.25f, 0.35f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("RoughnessScale")), Spec.SkinRoughnessOffset, 0.65f, 1.35f);
				ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("MicroRoughness")), Spec.SkinRoughnessOffset, 0.10f, 0.95f);
				// The assembled heads and bodies have none of the three below. (From the parent, so that a second pass adds nothing.)
				if (OwnSkinTint() && DynMat->Parent)
				{
					const bool bTinted = MultiplyVectorIfParamExists(DynMat->Parent, DynMat, FName(TEXT("Basecolor Global Multiply Post-Bake")), Spec.SkinTint, Spec.SkinTintMost);
					static int32 Told = 0;
					if (++Told <= 12)
					{
						UE_LOG(LogSpaceMetaHuman, Display, TEXT("[skin-tint] %s %s %.2f %.2f %.2f"), *DynMat->Parent->GetPathName(),
							bTinted ? TEXT("takes") : TEXT("has no control for"), Spec.SkinTint.R, Spec.SkinTint.G, Spec.SkinTint.B);
					}
				}
				MultiplyVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color_MAIN")), Spec.SkinTint);
				MultiplyVectorIfParamExists(BaseMat, DynMat, FName(TEXT("BaseColorTint")), Spec.SkinTint);
				MultiplyVectorIfParamExists(BaseMat, DynMat, FName(TEXT("SkinTint")), Spec.SkinTint);
				++AppliedDynMatCount;
				continue;
			}

			if (Zone == EGarmentSlotZone::Hair)
			{
				// Natural UE 5.8 MetaHuman M_hair_v4 / M_Facial_Hair melanin, redness, roughness & whiteness variation.
				// CRITICAL:
				//   1. On UE 5.8 M_hair_v4 (`MI_Hair_Cards`), `hairDye` defaults to (1,1,1,1) where Alpha=1.0
				//      is a 100% PURE WHITE DYE OVERRIDE that wipes out physical melanin (turning every
				//      character's hair bright white!). Setting `hairDye.A = 0.0` (and Ombre/Highlights/Region
				//      dye alphas & intensities to 0.0) restores authentic physical melanin/redness shading!
				//   2. Preserve M_hair_v4's authored `Roughness` (0.61) and only tune `HairRoughness` (0.37)
				//      so direct 100,000-lux sunlight never blows hair cards out to white specular glare.
				const FLinearColor NaturalHairTint = SanitizeNaturalHairColor(Spec.HairTint);
				const float Silver = Silvered(Spec.HairGreyAmount);
				const float SafeMelanin = FMath::Lerp(FMath::Clamp(Spec.HairMelanin, 0.52f, 0.95f), .06f, Silver);
				const float SafeRedness = FMath::Clamp(Spec.HairRedness, 0.04f, OwnHairColour() ? .30f : 0.55f);
				const float SafeRoughness = FMath::Clamp(Spec.HairRoughness, 0.44f, 0.68f);
				const float SafeWhite = FMath::Clamp(Spec.HairGreyAmount * 0.12f, 0.0f, 0.10f);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Use PerInstanceCustomData")), 0.0f);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("hairMelanin")), SafeMelanin);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Melanin")), SafeMelanin);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("hairRedness")), SafeRedness);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Redness")), SafeRedness);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("HairRoughness")), SafeRoughness);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Roughness")), 0.58f);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("WhiteAmount")), SafeWhite);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Whiteness")), SafeWhite);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("GreyAmount")), SafeWhite);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Ombre")), 0.0f);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Highlights")), 0.0f);
				SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Region")), 0.0f);
				// Long straight hair turns to one white sheet close under a lamp: every strand lies the same way,
				// so the whole of it is in the highlight together. A light's own highlight scale does not reach hair.
				// (Tried one number at a time on two heads: the sheet goes with these two and with nothing else.)
				static const float HairShine = [] { float Value = .3f; FParse::Value(FCommandLine::Get(), TEXT("HairShine="), Value); return Value; }();
				bool bShineSet = false;
				for (const TCHAR* Sheen : {TEXT("SpecEdge"), TEXT("SpecFront")})
				{
					bShineSet |= ScaleScalarIfParamExists(DynMat->Parent ? DynMat->Parent.Get() : BaseMat, DynMat, FName(Sheen), HairShine);
				}
				static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("HairProbe"));
				if (bProbe)
				{
					static TSet<FName> Said;
					bool bBefore = false;
					Said.Add(BaseMat->GetFName(), &bBefore);
					if (!bBefore)
					{
						TArray<FMaterialParameterInfo> Infos; TArray<FGuid> Ids;
						BaseMat->GetAllScalarParameterInfo(Infos, Ids);
						FString All;
						for (const FMaterialParameterInfo& Info : Infos)
						{
							float Before = 0.f, After = 0.f;
							BaseMat->GetScalarParameterValue(Info, Before);
							DynMat->GetScalarParameterValue(Info, After);
							All += FString::Printf(TEXT(" %s=%.3g>%.3g"), *Info.Name.ToString(), Before, After);
						}
						UE_LOG(LogSpaceMetaHuman, Display, TEXT("[hair-probe] %s shine=%d%s"), *BaseMat->GetName(), bShineSet, *All);
					}
				}
				// Those three are static switches in several styles, which leaves their own pigment at work: pale ends
				// on black hair, with a hard edge between. One head of hair has one pigment.
				static const bool bOldEnds = FParse::Param(FCommandLine::Get(), TEXT("PriorOmbre"));
				if (!bOldEnds)
				{
					for (const TCHAR* Part : {TEXT("Ombre"), TEXT("Highlights"), TEXT("Region")})
					{
						const FString Of(Part);
						SetScalarIfParamExists(BaseMat, DynMat, FName(*(Of + TEXT("Melanin"))), SafeMelanin);
						SetScalarIfParamExists(BaseMat, DynMat, FName(*(Of + TEXT("Redness"))), SafeRedness);
						SetScalarIfParamExists(BaseMat, DynMat, FName(*(Of + TEXT("Intensity"))), 0.0f);
					}
				}
				// Melanin alone gave everybody black hair with wine red edges: it lets through nothing but red, and
				// lighter values were kept out because they went white in the sun. Most of the colour is now given
				// outright, and a quarter is left to the melanin for the difference from strand to strand.
				FLinearColor Dye(0.0f, 0.0f, 0.0f, 0.0f);
				if (OwnHairColour())
				{
					Dye = HairPigment(Spec.HairTint);
					// Brows are thin: they need more depth than the hair to be seen at all, most of all on fair people.
					// (Not on old ones: black brows under white hair look painted on.)
					const FString Style = (DynMat->Parent ? DynMat->Parent->GetName() : BaseMat->GetName()).ToLower();
					if (Style.Contains(TEXT("eyebrow"))) { Dye *= FMath::Lerp(FMath::GetMappedRangeValueClamped(FVector2f(.01f, .10f), FVector2f(.7f, .22f), Dye.GetLuminance()), .5f, Silver); }
					Dye.A = FMath::Lerp(.75f, .88f, Silver);
				}
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("hairDye")), Dye);
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("OmbrehairDye")), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("HighlightshairDye")), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("RegionhairDye")), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("DyeColor")), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("RootColor")), NaturalHairTint);
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("TipColor")), NaturalHairTint);
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("BaseColorTint")), NaturalHairTint);
				SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Tint")), NaturalHairTint);
				++AppliedDynMatCount;
				continue;
			}

			// Garment / outfit zone color resolution
			FLinearColor ZoneColor = Spec.TorsoColor;
			switch (Zone)
			{
			case EGarmentSlotZone::Boots:      ZoneColor = Spec.BootsColor; break;
			case EGarmentSlotZone::Legs:       ZoneColor = Spec.LegsColor; break;
			case EGarmentSlotZone::TrimAccent: ZoneColor = Spec.TrimAccentColor; break;
			case EGarmentSlotZone::Jacket:     ZoneColor = Spec.JacketColor; break;
			case EGarmentSlotZone::Torso:
			default:                           ZoneColor = Spec.TorsoColor; break;
			}

			bool bAnyColorBound = false;
			// Official UE 5.8 MetaHuman Crowd Sample M_Fabric_Crowd (MI_Fabric_Crowd -> MI_crowd_*):
			//   1. MI_Fabric_Crowd defaults scalar `Use PerInstanceCustomData` to 1.0, which bypasses
			//      material vector parameters and reads MaterialExpressionPerInstanceCustomData3Vector
			//      debug defaults (hot pink #FF00EF + cyan #00FFFF) on non-instanced UChaosClothComponent!
			//      Forcing `Use PerInstanceCustomData = 0.0` switches cleanly onto our PBR vector colors
			//      while preserving all high-res cloth normal, AO, stitch, and wrinkle textures.
			//   2. M_Fabric_Crowd uses numbered FNames `diffuse_color_1`, `diffuse_color_2`,
			//      `B_diffuse_color_1`, `C_color`, and `div_fabric` (IsJeans).
			SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Use PerInstanceCustomData")), 0.0f);

			const FLinearColor SecondaryZoneColor =
				(Zone == EGarmentSlotZone::Torso || Zone == EGarmentSlotZone::Jacket)
					? Spec.JacketColor
					: ClampPbrAlbedo(ZoneColor * 0.65f, 0.025f, 0.42f);
			const FLinearColor VariationZoneColor = ClampPbrAlbedo(ZoneColor * 0.78f, 0.025f, 0.72f);
			const FLinearColor MutedTrimColor = ClampPbrAlbedo(
				FMath::Lerp(SecondaryZoneColor, Spec.TrimAccentColor, 0.30f),
				0.03f,
				0.45f);
			const FLinearColor MutedDenimDivColor = ClampPbrAlbedo(ZoneColor * 0.45f, 0.025f, 0.35f);

			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("diffuse_color_1")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("diffuse_color_2")), VariationZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("B_diffuse_color_1")), SecondaryZoneColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("C_color")), MutedTrimColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("div_fabric")), MutedDenimDivColor);

			// Unnumbered garment color parameter names (M_fabric_simpler / DefaultGarment / custom shaders)
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("diffuse_color")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("B_diffuse_color")), SecondaryZoneColor);

			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("BaseColor")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("BaseColorTint")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Tint")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("PrimaryColor")), Spec.TorsoColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("ClothColor")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("FabricColor")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("AlbedoTint")), ZoneColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color_01")), Spec.TorsoColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color1")), Spec.TorsoColor);
			bAnyColorBound |= SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Base")), ZoneColor);

			// Multi-zone outfit shaders (DefaultGarment / layered sci-fi uniforms)
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("SecondaryColor")), Spec.JacketColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color_02")), Spec.JacketColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color2")), Spec.LegsColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("AccentColor")), Spec.TrimAccentColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("TrimColor")), Spec.TrimAccentColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color_03")), Spec.TrimAccentColor);
			SetVectorIfParamExists(BaseMat, DynMat, FName(TEXT("Color3")), Spec.TrimAccentColor);

			// Fallback binding for custom/legacy dynamic materials that expect Tint / BaseColorTint
			if (!bAnyColorBound)
			{
				DynMat->SetVectorParameterValue(FName(TEXT("Tint")), ZoneColor);
				DynMat->SetVectorParameterValue(FName(TEXT("BaseColorTint")), ZoneColor);
			}

			// Fabric roughness & dust/wear surface modulation
			ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("Roughness")), Spec.OutfitRoughnessOffset, 0.15f, 0.96f);
			ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("RoughnessOffset")), Spec.OutfitRoughnessOffset, -0.25f, 0.35f);
			ShiftScalarIfParamExists(BaseMat, DynMat, FName(TEXT("RoughnessScale")), Spec.OutfitRoughnessOffset, 0.60f, 1.40f);
			SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("WearMaskStrength")), Spec.OutfitWearAmount);
			SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("WearAmount")), Spec.OutfitWearAmount);
			SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("DirtAmount")), Spec.OutfitWearAmount * 0.75f);
			SetScalarIfParamExists(BaseMat, DynMat, FName(TEXT("DustAmount")), Spec.OutfitWearAmount * 0.80f);

			++AppliedDynMatCount;
		}
	};

	if (BodyMesh)
	{
		ApplyToMeshComponent(BodyMesh, false, false, false);
	}

	for (USceneComponent* Part : ExtraParts)
	{
		UMeshComponent* MeshPart = Cast<UMeshComponent>(Part);
		if (!MeshPart)
		{
			continue;
		}
		if (MeshPart->ComponentHasTag(CustomUniformTag))
		{
			// Sealed work suits, the naval uniform and smuggler's coat keep
			// their authored livery. Civilian street clothes inherit local
			// dyes and the character's exact hand material and complexion.
			const int32 Hands = MeshPart->GetMaterialIndex(CivilianHandsSlot);
			if (Hands > 0 && BodyMesh)
			{
				if (UMaterialInterface* Skin = BodyMesh->GetMaterial(0))
				{
					MeshPart->SetMaterial(Hands, Skin);
				}
				UMaterialInterface* Fabrics = MeshPart->GetMaterial(0);
				if (UMaterialInstanceDynamic* Cloth = Fabrics ? MeshPart->CreateDynamicMaterialInstance(0, Fabrics) : nullptr)
				{
					const auto Dye = [&](const FName Name, const FLinearColor& Tint, const float Strength)
					{
						FLinearColor Woven;
						if (Fabrics->GetVectorParameterValue(FMaterialParameterInfo(Name), Woven)) { Cloth->SetVectorParameterValue(Name, OwnDye(Woven, Tint, Strength)); }
					};
					// -PriorClothTone: the thinner dyes from before, without patches of fading (orbital_fabrics.py, DYE_DEPTH).
					static const bool bPriorTone=FParse::Param(FCommandLine::Get(),TEXT("PriorClothTone"));
					FLinearColor Yarn;
					if (bPriorTone && Fabrics->GetVectorParameterValue(FMaterialParameterInfo(TEXT("YarnFinish")), Yarn) && Yarn.G > 1.1f)
					{
						Yarn.G /= 1.17f;
						Cloth->SetVectorParameterValue(TEXT("YarnFinish"), Yarn);
					}
					Dye(TEXT("FabricDrill"), Spec.TorsoColor, OwnDyeShare[0]);
					Dye(TEXT("FabricSecond"), Spec.JacketColor, OwnDyeShare[1]);
					FLinearColor Drill, Second, Shirt, Vest;
					if (Fabrics->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FabricDrill")), Drill) && Fabrics->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FabricSecond")), Second)
						&& Cloth->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FabricDrill")), Shirt) && Cloth->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FabricSecond")), Vest))
					{
						const UMaterialInterface* Outfit = Fabrics;
						while (const auto* Made = Cast<UMaterialInstanceDynamic>(Outfit)) { Outfit = Made->Parent; }
						CalmDye(Outfit ? Outfit->GetName() : FString(), Shirt, Vest);
						WideDye(Outfit ? Outfit->GetName() : FString(), Spec, Drill.Equals(Second, .002f), Shirt, Vest);
						ShirtOffSkin(Outfit ? Outfit->GetName() : FString(), Spec, Drill.Equals(Second, .002f), Shirt, Vest);
						// (An overall is one cloth, made in the colour of its trousers, which nobody dyes: the turned cuffs alone took a dye and shone like bandages.)
						FLinearColor Legs;
						if (Outfit && Outfit->GetName().Contains(TEXT("_fitter_")) && Fabrics->GetVectorParameterValue(FMaterialParameterInfo(TEXT("FabricTrouser")), Legs))
						{
							Shirt = FLinearColor(Legs.R*1.18f, Legs.G*1.18f, Legs.B*1.18f, Shirt.A);
						}
						Cloth->SetVectorParameterValue(TEXT("FabricDrill"), Shirt);
						Cloth->SetVectorParameterValue(TEXT("FabricSecond"), Vest);
					}
					Dye(TEXT("FabricAccent"), Spec.TrimAccentColor, OwnDyeShare[2]);
					Cloth->SetScalarParameterValue(TEXT("WearAmount"), Spec.OutfitWearAmount);
					++AppliedDynMatCount;
				}
			}
			continue;
		}
		const bool bIsFace = MeshPart->ComponentHasTag(FacePartTag);
		const bool bIsClothedSkinBody = MeshPart->ComponentHasTag(ClothedSkinBodyTag);
		const bool bIsGroomOrHair = MeshPart->IsA<UGroomComponent>()
			|| (MeshPart->ComponentHasTag(HeadPartTag) && !bIsFace);
		const bool bIsGarment = MeshPart->IsA<UChaosClothComponent>()
			|| (!bIsFace && !bIsGroomOrHair && !bIsClothedSkinBody);
		ApplyToMeshComponent(MeshPart, bIsFace, bIsGroomOrHair, bIsGarment);
	}
	ShadeScalp(ExtraParts, SanitizeNaturalHairColor(Spec.HairTint));

	return AppliedDynMatCount;
}

const TCHAR* SpaceMetaHuman::FacialMoodName(const ESpaceFacialMood Mood)
{
	switch (Mood)
	{
	case ESpaceFacialMood::Neutral:         return TEXT("Neutral");
	case ESpaceFacialMood::RelaxedSmile:    return TEXT("RelaxedSmile");
	case ESpaceFacialMood::Cheerful:        return TEXT("Cheerful");
	case ESpaceFacialMood::FocusedCombat:   return TEXT("FocusedCombat");
	case ESpaceFacialMood::DefensiveAlert:  return TEXT("DefensiveAlert");
	case ESpaceFacialMood::AngryHostile:    return TEXT("AngryHostile");
	case ESpaceFacialMood::FatiguedResting: return TEXT("FatiguedResting");
	case ESpaceFacialMood::PainFlinch:      return TEXT("PainFlinch");
	default:                                return TEXT("Neutral");
	}
}

ESpaceFacialMood SpaceMetaHuman::ResolveFacialMood(
	const FSpaceNpcAnimBridgeState& Bridge,
	const float HitReactAlpha)
{
	// 1. Acute pain flinch on HitReact takes highest priority.
	const FString MontageSlotLower = Bridge.ActiveCombatMontageSlot.ToString().ToLower();
	if (HitReactAlpha > 0.15f
		|| MontageSlotLower.Contains(TEXT("hitreact"))
		|| MontageSlotLower.Contains(TEXT("pain"))
		|| MontageSlotLower.Contains(TEXT("flinch")))
	{
		return ESpaceFacialMood::PainFlinch;
	}

	// 2. Fatigued droop when resting or sleeping in a bunk.
	const FString SlotLower = Bridge.ActiveSlotKind.ToString().ToLower();
	if (SlotLower.Contains(TEXT("sleep")) || SlotLower.Contains(TEXT("bunk")) || SlotLower.Contains(TEXT("lie_")))
	{
		return ESpaceFacialMood::FatiguedResting;
	}

	// 3. Focused combat scowl + squinting when aiming, in tactical cover, firing, or melee.
	const ESpaceLocomotionOverlay Overlay = Bridge.LayerSpec.Overlay;
	const bool bInCombatPose =
		Overlay == ESpaceLocomotionOverlay::ArmedAimRifle
		|| Overlay == ESpaceLocomotionOverlay::CombatCoverLow
		|| Overlay == ESpaceLocomotionOverlay::CombatCoverHigh
		|| Overlay == ESpaceLocomotionOverlay::HandToHandGuard
		|| Overlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow
		|| Bridge.WeaponForegripIKAlpha > 0.35f
		|| Bridge.RecoilPulseId > 0u
		|| Bridge.MeleeActionId > 0u;
	if (bInCombatPose)
	{
		return (Bridge.Mood == ESpaceConversationMood::Angry)
			? ESpaceFacialMood::AngryHostile
			: ESpaceFacialMood::FocusedCombat;
	}

	// 4. Explicit emotional conversation moods.
	if (Bridge.Mood == ESpaceConversationMood::Angry)
	{
		return ESpaceFacialMood::AngryHostile;
	}
	if (Bridge.Mood == ESpaceConversationMood::Defensive)
	{
		return ESpaceFacialMood::DefensiveAlert;
	}
	if (Bridge.Mood == ESpaceConversationMood::Cheerful)
	{
		return ESpaceFacialMood::Cheerful;
	}

	// 5. Relaxed soft smile in cafes, diners, bars, lounges, and plaza seating.
	const bool bInRelaxedVenue =
		Overlay == ESpaceLocomotionOverlay::SeatedBarDrink
		|| Overlay == ESpaceLocomotionOverlay::SeatedDinerEat
		|| Overlay == ESpaceLocomotionOverlay::HoldDrinkGlass
		|| SlotLower.Contains(TEXT("diner"))
		|| SlotLower.Contains(TEXT("bar"))
		|| SlotLower.Contains(TEXT("lounge"))
		|| SlotLower.Contains(TEXT("cafe"))
		|| SlotLower.Contains(TEXT("bench"))
		|| SlotLower.Contains(TEXT("cushion"));
	if (bInRelaxedVenue)
	{
		return ESpaceFacialMood::RelaxedSmile;
	}

	return ESpaceFacialMood::Neutral;
}

SpaceMetaHuman::FRigLogicCurveFrame SpaceMetaHuman::EvaluateExpressiveRigLogicCurves(
	const FSpaceFacialStateInput& Input)
{
	const float SafeWeight = FMath::IsFinite(Input.MoodWeight) ? FMath::Clamp(Input.MoodWeight, 0.0f, 1.0f) : 1.0f;
	const float SafeTime = FMath::IsFinite(Input.TimeSec) ? FMath::Max(Input.TimeSec, 0.0f) : 0.0f;
	const uint32 Seed = (Input.PersonalitySeed != 0u) ? Input.PersonalitySeed : 0x51A7F321u;
	const float HitAlpha = FMath::IsFinite(Input.HitReactAlpha) ? FMath::Clamp(Input.HitReactAlpha, 0.0f, 1.0f) : 0.0f;
	const float FatigueAlpha = FMath::IsFinite(Input.FatigueAlpha) ? FMath::Clamp(Input.FatigueAlpha, 0.0f, 1.0f) : 0.0f;

	const FExpressiveMoodPreset& Base = GetExpressiveMoodPreset(Input.Mood);
	const FExpressiveMoodPreset& Pain = GetExpressiveMoodPreset(ESpaceFacialMood::PainFlinch);
	const FExpressiveMoodPreset& Fatigue = GetExpressiveMoodPreset(ESpaceFacialMood::FatiguedResting);

	const auto BlendPresetField = [HitAlpha, FatigueAlpha](
		const float BaseVal,
		const float FatigueVal,
		const float PainVal) -> float
	{
		const float WithFatigue = FMath::Lerp(BaseVal, FatigueVal, FatigueAlpha);
		return FMath::Lerp(WithFatigue, PainVal, HitAlpha);
	};

	const float LiveSmile = FMath::Clamp(Input.DirectorSmile, 0.0f, 1.0f);
	const float LiveBrow = FMath::Clamp(Input.DirectorBrowFurrow, 0.0f, 1.0f);
	const float LiveJawTalk = Input.bIsSpeaking ? FMath::Clamp(Input.DirectorJawTalk, 0.0f, 1.0f) : 0.0f;

	float MouthSmile = BlendPresetField(Base.MouthSmile, Fatigue.MouthSmile, Pain.MouthSmile);
	if (LiveSmile > 0.0f && HitAlpha < 0.25f)
	{
		MouthSmile = FMath::Lerp(MouthSmile, LiveSmile, 0.28f);
	}
	const float MouthFrown = BlendPresetField(Base.MouthFrown, Fatigue.MouthFrown, Pain.MouthFrown);
	const float BrowRaise = BlendPresetField(Base.BrowRaise, Fatigue.BrowRaise, Pain.BrowRaise) + LiveJawTalk * 0.06f;
	float BrowFurrow = BlendPresetField(Base.BrowFurrow, Fatigue.BrowFurrow, Pain.BrowFurrow);
	if (LiveBrow > 0.0f)
	{
		BrowFurrow = FMath::Max(BrowFurrow, FMath::Lerp(BrowFurrow, LiveBrow, 0.35f));
	}
	const float EyeCheekRaise = BlendPresetField(Base.EyeCheekRaise, Fatigue.EyeCheekRaise, Pain.EyeCheekRaise);
	const float MouthPress = BlendPresetField(Base.MouthPress, Fatigue.MouthPress, Pain.MouthPress) * (1.0f - 0.35f * LiveJawTalk);
	const float EyeSquintInner = BlendPresetField(Base.EyeSquintInner, Fatigue.EyeSquintInner, Pain.EyeSquintInner);
	const float NoseWrinkle = BlendPresetField(Base.NoseWrinkle, Fatigue.NoseWrinkle, Pain.NoseWrinkle);
	const float EyeLidPress = BlendPresetField(Base.EyeLidPress, Fatigue.EyeLidPress, Pain.EyeLidPress);
	const float JawClench = BlendPresetField(Base.JawClench, Fatigue.JawClench, Pain.JawClench) * (1.0f - 0.45f * LiveJawTalk);
	const float BaseEyeDroop = BlendPresetField(Base.BaseEyeDroop, Fatigue.BaseEyeDroop, Pain.BaseEyeDroop);
	const float BaseJawOpen = BlendPresetField(Base.BaseJawOpen, Fatigue.BaseJawOpen, Pain.BaseJawOpen);

	// --- A. Natural Blink Cadence with Micro-Asymmetry & Occasional Double-Blink ---
	const float BlinkScale = FMath::Clamp(
		BlendPresetField(Base.BlinkIntervalScale, Fatigue.BlinkIntervalScale, Pain.BlinkIntervalScale),
		0.55f,
		2.0f);
	const float BaseBlinkPeriod = (2.6f + 2.8f * HashUnit01(Seed, 41u)) * BlinkScale;
	const float BlinkPhaseOffset = HashUnit01(Seed, 42u) * BaseBlinkPeriod;
	const float ShiftedBlinkTime = SafeTime + BlinkPhaseOffset;
	const uint32 BlinkCycleIdx = static_cast<uint32>(FMath::FloorToInt(ShiftedBlinkTime / FMath::Max(BaseBlinkPeriod, 0.5f)));
	const float CycleElapsed = FMath::Fmod(ShiftedBlinkTime, FMath::Max(BaseBlinkPeriod, 0.5f));

	constexpr float BlinkDurationSec = 0.14f;
	float BlinkEnv = EvaluateAsymmetricBlinkEnvelope(CycleElapsed, BlinkDurationSec);
	// ~16% of blink cycles execute a natural quick double-blink ~0.24s after the primary blink.
	if (HashUnit01(Seed ^ (BlinkCycleIdx * 0x45D9F3Bu), 43u) < 0.16f)
	{
		const float SecondBlinkEnv = EvaluateAsymmetricBlinkEnvelope(CycleElapsed - 0.24f, BlinkDurationSec);
		BlinkEnv = FMath::Max(BlinkEnv, SecondBlinkEnv * 0.92f);
	}
	const float BlinkAsym = HashSigned(Seed ^ (BlinkCycleIdx * 0x27D4EB2Du), 44u) * 0.035f;
	const float DroopScaled = FMath::Clamp(BaseEyeDroop * SafeWeight, 0.0f, 0.95f);
	const float BlinkL = FMath::Clamp(FMath::Max(DroopScaled, BlinkEnv * (1.0f + BlinkAsym)), 0.0f, 1.0f);
	const float BlinkR = FMath::Clamp(FMath::Max(DroopScaled, BlinkEnv * (1.0f - BlinkAsym)), 0.0f, 1.0f);

	// --- B. Eye-Dart Saccades Toward Gaze Target ---
	const float SaccadeSpeed = FMath::Clamp(
		BlendPresetField(Base.SaccadeSpeedScale, Fatigue.SaccadeSpeedScale, Pain.SaccadeSpeedScale),
		0.3f,
		1.8f);
	const float SaccadePeriod = FMath::Clamp((1.05f + 0.95f * HashUnit01(Seed, 51u)) / SaccadeSpeed, 0.55f, 3.2f);
	const float ShiftedSaccadeTime = SafeTime + HashUnit01(Seed, 52u) * SaccadePeriod;
	const uint32 SaccadeEpoch = static_cast<uint32>(FMath::FloorToInt(ShiftedSaccadeTime / SaccadePeriod));
	const float SaccadeLocalT = FMath::Fmod(ShiftedSaccadeTime, SaccadePeriod);
	const float SaccadeSettle = 1.0f - FMath::Exp(-32.0f * SaccadeLocalT);

	const auto EvalSaccadeOffset = [Seed, SaccadeSpeed](const uint32 Epoch, float& OutYawRad, float& OutPitchRad)
	{
		const uint32 Key = Seed ^ (Epoch * 0x9E3779B9u);
		const float MagDeg = (1.0f + 2.2f * HashUnit01(Key, 53u)) * FMath::Clamp(SaccadeSpeed, 0.5f, 1.35f);
		const float AngleRad = HashUnit01(Key, 54u) * UE_TWO_PI;
		const float MagRad = FMath::DegreesToRadians(MagDeg);
		OutYawRad = MagRad * FMath::Cos(AngleRad);
		OutPitchRad = MagRad * 0.65f * FMath::Sin(AngleRad);
	};

	float PrevSacYaw = 0.0f;
	float PrevSacPitch = 0.0f;
	float CurSacYaw = 0.0f;
	float CurSacPitch = 0.0f;
	EvalSaccadeOffset(SaccadeEpoch > 0u ? (SaccadeEpoch - 1u) : 0u, PrevSacYaw, PrevSacPitch);
	EvalSaccadeOffset(SaccadeEpoch, CurSacYaw, CurSacPitch);

	const float ClampedLookYaw = FMath::IsFinite(Input.LookYawRad) ? FMath::Clamp(Input.LookYawRad, -0.75f, 0.75f) : 0.0f;
	const float ClampedLookPitch = FMath::IsFinite(Input.LookPitchRad) ? FMath::Clamp(Input.LookPitchRad, -0.50f, 0.50f) : 0.0f;
	const float FatigueDownBias = -0.14f * FMath::Max(FatigueAlpha, Input.Mood == ESpaceFacialMood::FatiguedResting ? 1.0f : 0.0f);
	const float FinalEyeYaw = ClampedLookYaw + FMath::Lerp(PrevSacYaw, CurSacYaw, SaccadeSettle);
	const float FinalEyePitch = ClampedLookPitch + FatigueDownBias + FMath::Lerp(PrevSacPitch, CurSacPitch, SaccadeSettle);

	constexpr float EyeYawFullRad = 0.56f;
	constexpr float EyePitchFullRad = 0.38f;
	const float EyeLookRight = FMath::Clamp(FinalEyeYaw / EyeYawFullRad, 0.0f, 1.0f);
	const float EyeLookLeft = FMath::Clamp(-FinalEyeYaw / EyeYawFullRad, 0.0f, 1.0f);
	const float EyeLookUp = FMath::Clamp(FinalEyePitch / EyePitchFullRad, 0.0f, 1.0f);
	const float EyeLookDown = FMath::Clamp(-FinalEyePitch / EyePitchFullRad, 0.0f, 1.0f);

	// --- C. Speech Lip & Jaw Articulation + Pain/Fatigue Mouth Overlay ---
	const float SafeSpeechEnergy = FMath::IsFinite(Input.SpeechEnergy) ? FMath::Clamp(Input.SpeechEnergy, 0.0f, 1.5f) : 1.0f;
	float JawOpen = FMath::Clamp(BaseJawOpen * SafeWeight, 0.0f, 0.85f);
	float FunnelUpper = 0.0f;
	float FunnelLower = 0.0f;
	float UpperLipRaise = FMath::Clamp((NoseWrinkle * 0.45f) * SafeWeight, 0.0f, 0.65f);
	float LowerLipDepress = FMath::Clamp((BaseJawOpen * 0.35f) * SafeWeight, 0.0f, 0.55f);
	float MouthStretch = FMath::Clamp((MouthFrown * 0.30f) * SafeWeight, 0.0f, 0.55f);

	if (Input.bIsSpeaking && SafeSpeechEnergy > 0.01f)
	{
		const float Phase = SafeTime + HashUnit01(Seed, 61u) * UE_TWO_PI;
		const float SyllA = 0.5f + 0.5f * FMath::Sin(Phase * 7.2f);
		const float SyllB = 0.5f + 0.5f * FMath::Sin(Phase * 12.6f + 1.3f);
		const float PhraseGate = 0.35f + 0.65f * (0.5f + 0.5f * FMath::Sin(Phase * 2.4f + 0.5f));
		const float RawEnv = FMath::Clamp((0.58f * SyllA + 0.42f * SyllB) * PhraseGate, 0.0f, 1.0f);
		const float SyllAmp = (LiveJawTalk > 0.05f) ? FMath::Lerp(RawEnv, LiveJawTalk, 0.45f) : RawEnv;

		const float VowelShape = 0.5f + 0.5f * FMath::Sin(Phase * 4.9f + 0.7f);
		const float FunnelAmp = SyllAmp * VowelShape * SafeSpeechEnergy;
		const float StretchAmp = SyllAmp * (1.0f - VowelShape) * SafeSpeechEnergy;

		JawOpen = FMath::Clamp(FMath::Max(JawOpen, SyllAmp * 0.52f * SafeSpeechEnergy), 0.0f, 0.85f);
		FunnelUpper = FMath::Clamp(FunnelAmp * 0.42f, 0.0f, 0.65f);
		FunnelLower = FMath::Clamp(FunnelAmp * 0.36f, 0.0f, 0.60f);
		UpperLipRaise = FMath::Clamp(FMath::Max(UpperLipRaise, SyllAmp * 0.24f * SafeSpeechEnergy), 0.0f, 0.65f);
		LowerLipDepress = FMath::Clamp(FMath::Max(LowerLipDepress, SyllAmp * 0.32f * SafeSpeechEnergy), 0.0f, 0.55f);
		MouthStretch = FMath::Clamp(FMath::Max(MouthStretch, StretchAmp * 0.36f), 0.0f, 0.55f);
	}

	// --- D. Assemble All 40 Official UE 5.8 MetaHuman DNA Curves Strictly Clamped in [0, 1] ---
	const auto ScaleMood = [SafeWeight](const float V) -> float
	{
		return FMath::Clamp(V * SafeWeight, 0.0f, 1.0f);
	};

	// Subtle organic bilateral micro-asymmetry for expressive realism (+/- 2% on smiles/brows)
	const float SmileAsym = HashSigned(Seed, 71u) * 0.02f;
	const float BrowAsym = HashSigned(Seed, 72u) * 0.02f;

	FRigLogicCurveFrame Frame;
	Frame.Curves.Reserve(40);

	// 1. 19 Mood & Expressive DNA curves
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthCornerPullL")), FMath::Clamp(ScaleMood(MouthSmile) * (1.0f + SmileAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthCornerPullR")), FMath::Clamp(ScaleMood(MouthSmile) * (1.0f - SmileAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthCornerDepressL")), ScaleMood(MouthFrown)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthCornerDepressR")), ScaleMood(MouthFrown)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_browRaiseInL")), FMath::Clamp(ScaleMood(BrowRaise) * (1.0f + BrowAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_browRaiseInR")), FMath::Clamp(ScaleMood(BrowRaise) * (1.0f - BrowAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_browDownL")), FMath::Clamp(ScaleMood(BrowFurrow) * (1.0f - BrowAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_browDownR")), FMath::Clamp(ScaleMood(BrowFurrow) * (1.0f + BrowAsym), 0.0f, 1.0f)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeCheekRaiseL")), ScaleMood(EyeCheekRaise)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeCheekRaiseR")), ScaleMood(EyeCheekRaise)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthPressU")), ScaleMood(MouthPress)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeSquintInnerL")), ScaleMood(EyeSquintInner)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeSquintInnerR")), ScaleMood(EyeSquintInner)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_noseWrinkleL")), ScaleMood(NoseWrinkle)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_noseWrinkleR")), ScaleMood(NoseWrinkle)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLidPressL")), ScaleMood(EyeLidPress)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLidPressR")), ScaleMood(EyeLidPress)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_jawClenchL")), ScaleMood(JawClench)});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_jawClenchR")), ScaleMood(JawClench)});

	// 2. 2 Blink curves (with micro-asymmetry + fatigue/pain lid closure)
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeBlinkL")), BlinkL});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeBlinkR")), BlinkR});

	// 3. 8 Eye-dart saccade & gaze curves
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookLeftL")), EyeLookLeft});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookLeftR")), EyeLookLeft});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookRightL")), EyeLookRight});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookRightR")), EyeLookRight});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookUpL")), EyeLookUp});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookUpR")), EyeLookUp});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookDownL")), EyeLookDown});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_eyeLookDownR")), EyeLookDown});

	// 4. 11 Speech lip & jaw articulation curves
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_jawOpen")), JawOpen});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthFunnelUL")), FunnelUpper});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthFunnelUR")), FunnelUpper});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthFunnelDL")), FunnelLower});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthFunnelDR")), FunnelLower});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthUpperLipRaiseL")), UpperLipRaise});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthUpperLipRaiseR")), UpperLipRaise});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthLowerLipDepressL")), LowerLipDepress});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthLowerLipDepressR")), LowerLipDepress});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthStretchL")), MouthStretch});
	Frame.Curves.Add({FName(TEXT("CTRL_expressions_mouthStretchR")), MouthStretch});

	return Frame;
}

SpaceMetaHuman::FRigLogicCurveFrame SpaceMetaHuman::EvaluateExpressiveRigLogicCurves(
	const FSpaceNpcAnimBridgeState& Bridge,
	const float TimeSec,
	const uint32 PersonalitySeed,
	const float LookYawRad,
	const float LookPitchRad,
	const float MoodWeight,
	const float HitReactAlpha)
{
	FSpaceFacialStateInput Input;
	Input.Mood = ResolveFacialMood(Bridge, HitReactAlpha);
	Input.MoodWeight = MoodWeight;
	Input.TimeSec = TimeSec;
	Input.PersonalitySeed = PersonalitySeed;
	Input.LookYawRad = LookYawRad;
	Input.LookPitchRad = LookPitchRad;
	Input.bIsSpeaking = Bridge.bIsSpeaking;
	Input.SpeechEnergy = 1.0f;
	Input.DirectorJawTalk = Bridge.FacialWeights.JawTalk;
	Input.DirectorSmile = Bridge.FacialWeights.Smile;
	Input.DirectorBrowFurrow = Bridge.FacialWeights.BrowFurrow;
	Input.HitReactAlpha = HitReactAlpha;
	Input.FatigueAlpha = (Input.Mood == ESpaceFacialMood::FatiguedResting) ? 1.0f : 0.0f;
	return EvaluateExpressiveRigLogicCurves(Input);
}

SpaceMetaHuman::EFaceLodTier SpaceMetaHuman::UpdateFaceLodAndRigLogic(
	AActor* Owner,
	const FSpaceNpcAnimBridgeState& Bridge,
	const int32 GivenRank,
	const float LookYawRad,
	const float LookPitchRad,
	const float MoodWeight)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePrepareFace);
	// Only people on a place's own list get a rank. The rest, a ship's crew above all, came with the number of locals about, and in a busy
	// port lost their stubble at arm's length: whoever is that near and has no rank counts as the nearest.
	static const bool bPriorRank = FParse::Param(FCommandLine::Get(), TEXT("PriorNearRank"));
	const ASpaceNpc* Ranked = bPriorRank || Bridge.ViewerDistanceCm > 620.f ? nullptr : Cast<ASpaceNpc>(Owner);
	const int32 ActiveNearFaceCount = Ranked && Ranked->GetNearFaceSlotIndex() == INDEX_NONE ? 0 : GivenRank;
	const EFaceLodTier Tier = EvaluateFaceLodTier(Bridge.ViewerDistanceCm, ActiveNearFaceCount);
	if (!Owner)
	{
		return Tier;
	}

	USkeletalMeshComponent* FaceComp = FindFaceComponent(Owner);
	USkeletalMeshComponent* BodyComp = nullptr;
	if (FaceComp)
	{
		BodyComp = Cast<USkeletalMeshComponent>(FaceComp->GetAttachParent());
	}
	if (!BodyComp)
	{
		TInlineComponentArray<USkeletalMeshComponent*, 8> SkelComps;
		Owner->GetComponents<USkeletalMeshComponent>(SkelComps);
		for (USkeletalMeshComponent* Comp : SkelComps)
		{
			if (Comp && Comp != FaceComp && !Comp->ComponentHasTag(HeadPartTag)
				&& !Comp->ComponentHasTag(ClothedSkinBodyTag) && !Comp->ComponentHasTag(CustomUniformTag))
			{
				BodyComp = Comp;
				break;
			}
		}
	}

	if (Tier == EFaceLodTier::NearRigLogic)
	{
		bool bNewFace = false;
		if (FaceComp)
		{
			if (UClass* FaceAnimClass = ResolveFaceAnimClass())
			{
				if (FaceComp->LeaderPoseComponent.IsValid())
				{
					FaceComp->SetLeaderPoseComponent(nullptr);
				}
				if (BodyComp)
				{
					const FTickPrerequisite BodyPrereq(BodyComp, BodyComp->PrimaryComponentTick);
					if (!FaceComp->PrimaryComponentTick.GetPrerequisites().Contains(BodyPrereq))
					{
						FaceComp->AddTickPrerequisiteComponent(BodyComp);
					}
				}
				if (FaceComp->GetAnimClass() != FaceAnimClass)
				{
					FaceComp->SetAnimInstanceClass(FaceAnimClass);
					FaceComp->SetComponentTickEnabled(true);
					bNewFace = true;
				}
			}
			// The body moves on while nobody looks. A face that does not is drawn once where the head used to be
			// when the view comes round: a head in the air over somebody who has since sat or knelt down.
			static const bool bPriorFaceUnseen = FParse::Param(FCommandLine::Get(), TEXT("PriorFaceUnseen"));
			if (bPriorFaceUnseen) { bNewFace = false; }
			else if (BodyComp) { FaceComp->VisibilityBasedAnimTickOption = BodyComp->VisibilityBasedAnimTickOption; }

			float EffectiveLookYaw = LookYawRad;
			float EffectiveLookPitch = LookPitchRad;
			if (FMath::IsNearlyZero(EffectiveLookYaw) && FMath::IsNearlyZero(EffectiveLookPitch) && Bridge.bHasLookAtTarget)
			{
				USpaceAnimInstance::ComputeClampedLookAtAngles(
					Owner->GetActorLocation(),
					Owner->GetActorForwardVector(),
					Bridge.PlanetUpWorld,
					Bridge.LookAtWorldCm,
					EffectiveLookYaw,
					EffectiveLookPitch);
				// Neck/head turn handles ~65% of gaze; eyes lead the residual ~35% cleanly.
				EffectiveLookYaw *= 0.40f;
				EffectiveLookPitch *= 0.45f;
			}

			const ESpaceFacialMood ExpressiveMood = ResolveFacialMood(Bridge);

			if (USpaceFaceAnimInstance* FaceAnim = Cast<USpaceFaceAnimInstance>(FaceComp->GetAnimInstance()))
			{
				// Enrich live bridge weights from the expressive facial mood state machine
				// (combat focus scowl, cafe/lounge soft smile, rest fatigue, HitReact flinch)
				// while preserving explicit conversational moods intact.
				FSpaceNpcAnimBridgeState EnrichedBridge = Bridge;
				float EffectiveMoodWeight = MoodWeight;
				if (ExpressiveMood == ESpaceFacialMood::FocusedCombat)
				{
					if (EnrichedBridge.Mood == ESpaceConversationMood::Neutral)
					{
						EnrichedBridge.Mood = ESpaceConversationMood::Defensive;
					}
					EnrichedBridge.FacialWeights.BrowFurrow = FMath::Max(EnrichedBridge.FacialWeights.BrowFurrow, 0.78f);
				}
				else if (ExpressiveMood == ESpaceFacialMood::PainFlinch)
				{
					EnrichedBridge.Mood = ESpaceConversationMood::Angry;
					EnrichedBridge.FacialWeights.BrowFurrow = 0.90f;
				}
				else if (ExpressiveMood == ESpaceFacialMood::RelaxedSmile)
				{
					EnrichedBridge.FacialWeights.Smile = FMath::Max(EnrichedBridge.FacialWeights.Smile, 0.42f);
				}
				else if (ExpressiveMood == ESpaceFacialMood::FatiguedResting)
				{
					EffectiveMoodWeight = FMath::Min(MoodWeight, 0.45f);
					EffectiveLookPitch = FMath::Min(EffectiveLookPitch, -0.18f);
				}
				EnrichedBridge.FacialWeights.Laugh = static_cast<float>(FSpaceDailyLife::Mirth(Owner));
				// (Hurt, and it shows: they lay there bleeding with the face of somebody asleep.)
				if (const ASpaceNpc* Someone = Cast<ASpaceNpc>(Owner)) { EnrichedBridge.FacialWeights.Pain = static_cast<float>(Someone->Hurting()); }
				if (EnrichedBridge.FacialWeights.Pain > .2f) { EnrichedBridge.Mood = ESpaceConversationMood::Angry; } // (the brow down and drawn together)
				FaceAnim->ApplyBridgeState(EnrichedBridge, BodyComp, EffectiveLookYaw, EffectiveLookPitch, EffectiveMoodWeight);
				if (bNewFace)
				{
					FaceComp->TickAnimation(0.f, false);
					FaceComp->RefreshBoneTransforms();
				}
			}
			else
			{
				const float WorldTimeSec = Owner->GetWorld() ? static_cast<float>(Owner->GetWorld()->GetTimeSeconds()) : 0.0f;
				const uint32 OwnerSeed = GetTypeHash(Owner->GetFName()) ^ static_cast<uint32>(Owner->GetUniqueID() * 2654435761u);
				const FRigLogicCurveFrame Frame = EvaluateExpressiveRigLogicCurves(
					Bridge,
					WorldTimeSec,
					OwnerSeed,
					EffectiveLookYaw,
					EffectiveLookPitch,
					MoodWeight);
				for (const TPair<FName, float>& Entry : Frame.Curves)
				{
					FaceComp->SetMorphTarget(Entry.Key, Entry.Value, false);
				}
			}
		}
		if (BodyComp)
		{
			BodyComp->bEnableUpdateRateOptimizations = false;
		}
		// A face that skips frames while its body does not comes away from the collar on any quick move.
		static const bool bPriorFaceRate = FParse::Param(FCommandLine::Get(), TEXT("PriorFaceRate"));
		if (FaceComp && !bPriorFaceRate) { FaceComp->bEnableUpdateRateOptimizations = false; }
	}
	else
	{
		if (FaceComp)
		{
			if (FaceComp->GetAnimClass() != nullptr)
			{
				FaceComp->SetAnimInstanceClass(nullptr);
			}
			if (BodyComp)
			{
				static const bool bPriorFaceOrder = FParse::Param(FCommandLine::Get(), TEXT("PriorFaceOrder"));
				const FTickPrerequisite BodyPrereq(BodyComp, BodyComp->PrimaryComponentTick);
				if (bPriorFaceOrder && FaceComp->PrimaryComponentTick.GetPrerequisites().Contains(BodyPrereq))
				{
					FaceComp->RemoveTickPrerequisiteComponent(BodyComp);
				}
				if (FaceComp->LeaderPoseComponent.Get() != BodyComp)
				{
					FaceComp->SetLeaderPoseComponent(BodyComp, false);
				}
			}
			FaceComp->ClearMorphTargets();
		}
		if (BodyComp)
		{
			BodyComp->bEnableUpdateRateOptimizations = true;
		}
	}

	// Keep UGroomComponent Cards vs Strands and ForcedLOD synchronized across all LOD transitions:
	// - Trimmed OPTIMIZED/MEDIUM grooms (Strands CurveCount <= 1) ALWAYS stay on valid Cards at their
	//   exact FirstValidCardsLodIndex (LOD 3) so hair/eyebrows/beards render crisply at every distance
	//   and never drop to NoneGeometry or trigger HairStrandsVoxelization on dummy 1-curve strands.
	// - Full-strand grooms restore Strands at Near/Mid and switch to Cards at FarCards when valid.
	{
		TInlineComponentArray<UGroomComponent*, 8> Grooms;
		Owner->GetComponents<UGroomComponent>(Grooms);
		for (UGroomComponent* GroomComp : Grooms)
		{
			if (!GroomComp || !GroomComp->GroomAsset)
			{
				continue;
			}
			HangHair(GroomComp, Owner->GetActorUpVector());
			// Brows, beard and lashes are small, and their bounds do not quite follow the face: close by they were culled while in plain sight, and a
			// moustache at arm's length too. -PriorBrowBounds: as they come.
			static const bool bPriorBounds = FParse::Param(FCommandLine::Get(), TEXT("PriorBrowBounds"));
			if (!bPriorBounds && !GroomComp->GroomAsset->GetName().StartsWith(TEXT("Hair_")) && GroomComp->BoundsScale != 6.f) { GroomComp->SetBoundsScale(6.f); }
			const bool bHasValidCards = GroomAssetSupportsCards(GroomComp->GroomAsset);
			const bool bHasUsableStrands = GroomAssetHasUsableStrands(GroomComp->GroomAsset);
			const int32 FirstCardsLod = FirstValidCardsLodIndex(GroomComp->GroomAsset);
			// Single hairs cost far more than cards and are lost beyond a few metres: they are for the nearest few people. Those
			// with only hairs to them (stubble) are left out further off; the portraits keep theirs as before.
			bool bHairs = true;
			if (!PriorNearHair() && GroomComp->GroomAsset->GetPathName().Contains(TEXT("/MHC_crown/")))
			{
				const bool bNow = !GroomComp->bUseCards && GroomComp->IsVisible();
				// (-CardsUpClose: a film's look at what the ninth person in a crowd wears.)
				static const bool bCards = FParse::Param(FCommandLine::Get(), TEXT("CardsUpClose"));
				bHairs = !bCards && ActiveNearFaceCount < (bNow ? 8 : 6) && Bridge.ViewerDistanceCm < (bNow ? 620.f : 520.f);
				if (!bHasValidCards && GroomComp->GetVisibleFlag() != bHairs) { GroomComp->SetVisibility(bHairs); }
			}
			// (Of this one pair nothing is to be seen as single hairs, a film of 25 Dec shows; its cards are good.)
			static const bool bPriorBrows = FParse::Param(FCommandLine::Get(), TEXT("PriorBrows"));
			if (!bPriorBrows && bHasValidCards && GroomComp->GroomAsset->GetName().Contains(TEXT("Eyebrows_M_SlightArch"))) { bHairs = false; }
			const bool bTargetUseCards = ResolveGroomUseCards(
				!bHairs,
				bHasValidCards,
				Tier,
				bHasUsableStrands);
			if (GroomComp->bUseCards != bTargetUseCards)
			{
				GroomComp->SetUseCards(bTargetUseCards);
			}
			const int32 TargetForcedLod = ResolveGroomForcedLod(bTargetUseCards, FirstCardsLod, Tier);
			if (GroomComp->GetForcedLOD() != TargetForcedLod)
			{
				GroomComp->SetForcedLOD(TargetForcedLod);
			}
		}
	}

	return Tier;
}
