// Full-density scanned plants underfoot, the same plants collected in
// immutable Nanite clumps beyond and a projected leaf layer in the distance.
// All representations live on a fixed planetary grid, independent of the eye.
#include "PlanetActor.h"

#include "Async/ParallelFor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "GrassCardBounds.h"
#include "GrassCardSlant.h"
#include "PlanetFieldCardVisibility.h"
#include "PlanetGrassWindow.h"
#include "PlanetNoise.h"
#include "PlanetUnreal.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Tasks/Task.h"

namespace FieldStream
{
	namespace Geo = planet::grass;
	using FGround = TSharedPtr<const Geo::PagePatch, ESPMode::ThreadSafe>;
	constexpr int32 GroupCount=24, Direct=GroupCount, Cards=Direct+3, Bins=Cards+3;
	constexpr double BlendOutM=240., CardEndM=272.;
	// Out to here every plant is drawn by itself, with the material of the near grass; past it the baked groups begin. (-FieldWholeM= for comparison)
	double WholeM()
	{
		static const double Whole=[]() { double M=46.; FParse::Value(FCommandLine::Get(),TEXT("FieldWholeM="),M); return FMath::Clamp(M,20.,200.); }();
		return Whole;
	}
	// Three numbers after a switch, or what stands here.
	FLinearColor Three(const TCHAR* Switch,FLinearColor V)
	{
		FString Text; TArray<FString> Parts;
		if (FParse::Value(FCommandLine::Get(),Switch,Text,false) && Text.ParseIntoArray(Parts,TEXT(","))==3) { V=FLinearColor(FCString::Atof(*Parts[0]),FCString::Atof(*Parts[1]),FCString::Atof(*Parts[2])); }
		return V;
	}
	// The shallow and overhead WPO fades finish at 158 m and 224 m.
	static_assert(BlendOutM>=224.+16.);
	static_assert(CardEndM>=248.+16. && CardEndM>=BlendOutM);
	// Include the largest focal scale and both the planner and blend guards.
	constexpr double EmptyAltitudeM=1000.;
	static_assert(EmptyAltitudeM>2.*CardEndM+34.);
	// How far the groups stand. (-PriorFieldGrass: the material and the end of before 25 Dec; -FieldEndM= for comparison; -FieldSeen=gain,root,ambient from above)
	bool OldGrass() { static const bool bOld=FParse::Param(FCommandLine::Get(),TEXT("PriorFieldGrass")); return bOld; } // (the brown leaf past 46 m)
	double GroupsEndM()
	{
		static const double End=[]() { double M=OldGrass() ? BlendOutM : 480.; if (!OldGrass()) { FParse::Value(FCommandLine::Get(),TEXT("FieldEndM="),M); } return FMath::Clamp(M,120.,960.); }();
		return End;
	}
	constexpr int32 MaxRecords=6500000;
	constexpr int32 MaxPages=70000;
	constexpr uint8 AsRoots=1, AsGroups=2, AsCards=4;
	constexpr int32 Floats(int32 Bin) { return Bin>=Cards ? 16 : 4; }

	// Match nearbyPages' search cone at maximum zoom. The page lookup
	// pads by 2.5 page widths, and a page can straddle a tile centre.
	// Use an extra width for that overlap. This only filters dirty
	// notifications, never the number or density of requested plants.
	bool TouchesWindow(TConstArrayView<uint64> Keys,planet::Vec3d Eye,double RadiusM)
	{
		const double ReachM=2.*FMath::Max(CardEndM,GroupsEndM())+18.+6.;
		const double RangeM=planet::length(Eye);
		if (RangeM<=ReachM) { return true; }
		const auto Direction=planet::normalized(Eye);
		const double PageM=planet::nodeEdgeLengthM({0,Geo::pageLevel,0,0},RadiusM);
		const double ArcM=RadiusM*FMath::Asin(ReachM/RangeM)+4.*PageM;
		for (uint64 Key:Keys)
		{
			const auto Node=planet::unpackNodeId(Key);
			const double SpanM=ArcM+planet::nodeEdgeLengthM(Node,RadiusM);
			const auto Offset=(planet::nodeCenterDirection(Node)-Direction)*RadiusM;
			if (planet::dot(Offset,Offset)<=SpanM*SpanM) { return true; }
		}
		return false;
	}

	// A page is supported by one tile or a complete set of four fine
	// children. On a fresh approach those children can arrive separately.
	// Never project plants onto a partial page or onto a queued mesh.
	using FVisible = TMap<uint64,TObjectPtr<UProceduralMeshComponent>>;
	bool Supported(const FVisible& Visible, uint64 Owner)
	{
		if (!Visible.Contains(Owner)) { return false; }
		const auto Tile=planet::unpackNodeId(Owner);
		if (Tile.level<=Geo::pageLevel) { return true; }
		for (uint32 Q=0; Q<4; ++Q)
		{
			const planet::NodeId Child{Tile.face,Tile.level,(Tile.x&~1u)|(Q&1u),(Tile.y&~1u)|(Q>>1)};
			if (!Visible.Contains(planet::packNodeId(Child))) { return false; }
		}
		return true;
	}

	// When a tile of ground gives way to finer ones, its grass stays as it stands until the new pages are there, and both change in one frame. It used to go at once,
	// and in flight a bare patch of forty metres ran before the eye at every exchange. (A new patch begins in the shape of the old one, so nothing floats.)
	bool HoldsPages() { static const bool bHold=!FParse::Param(FCommandLine::Get(),TEXT("PriorFieldSwap")); return bHold; }

	// A terrain edit clears the stream. Within one model, the ancestor or
	// first L16 child uniquely identifies all contacts in an L15 page.
	struct FIdentity
	{
		uint64 Owner=0;
		uint8 Form=0;
		bool operator==(const FIdentity&) const = default;
	};

	// A card entering or leaving the overlap need not re-upload a whole
	// page of roots. An unchanged page may live in either bank, but a
	// partially retained page must share the origin of its additions.
	struct FResident
	{
		FIdentity Identity;
		int32 Bank=0;
		int32 Records=0;
		int32 Replacement=INDEX_NONE;
		bool bUnchanged=false;
		bool bWaits=false; // its turn comes with the next plan
		bool bLaidAnew=false; // this plan brings its successor, with or without plants in common

		uint8 SharedWith(const FIdentity& Next,int32 Target,bool bDirty)
		{
			bUnchanged=!bDirty && Identity==Next;
			if (bDirty || Bank!=Target || Identity.Owner!=Next.Owner) { return 0; }
			return uint8(Identity.Form & Next.Form);
		}
	};

	// -GrassInParts: at 200 m/s seventeen hundred pages change in a second, and they changed in one picture: 60 to 250 ms on the game's own thread, once or twice a second, were nearly all of the
	// hitches of a low flight (a quarter of a microsecond for a plant that comes, half of that for one that goes, by 749 changes on record). Now a plan changes no more than one picture can bear,
	// the nearest first, and the next plan goes on from there. What has to wait stays as it stands. Until seen.
	bool InParts() { static const bool bOn=FParse::Param(FCommandLine::Get(),TEXT("GrassInParts")); return bOn; }
	constexpr double PlantsPerS=900000.; // (that come or go; the flight above needs six hundred thousand)

	struct FRemoval
	{
		uint64 Key;
		int32 Replacement;
	};

	// Keep the overlapping pages in their original component space while
	// new pages move to a fresh origin. At most two banks can be resident.
	constexpr int32 Banks=2;
	int32 TargetBank(planet::Vec3d Eye,planet::Vec3d Origin,int32 ActiveBank)
	{
		return planet::length(Eye-Origin)>1800. ? 1-ActiveBank : ActiveBank;
	}

	struct FPage
	{
		FIdentity Identity;
		int32 Bank=0;
		FBox Bounds{ForceInit};
		TArray<FPrimitiveInstanceId> Handles[Bins];
		int32 Tufts=0;
		int32 Groups=0;
		int32 Roots=0;
		int32 Sheaves=0;

		int32 Departures(uint8 Keep) const
		{
			return ((Keep&AsRoots)?0:Roots)+((Keep&AsGroups)?0:Groups)+((Keep&AsCards)?0:Sheaves);
		}

		void RetireTo(FPage* Next,uint8 Keep,TArray<FPrimitiveInstanceId>* Departing)
		{
			if (Next)
			{
				// A shared owner has exactly the same planet-space bounds.
				Next->Bounds=Bounds;
				if (Keep&AsRoots) { Next->Roots=Roots; }
				if (Keep&AsGroups) { Next->Groups=Groups; }
				if (Keep&AsCards) { Next->Sheaves=Sheaves; }
				if (Keep&(AsRoots|AsGroups)) { Next->Tufts=Tufts; }
			}
			for (int32 I=0; I<Bins; ++I)
			{
				const uint8 Layer=I<Direct ? AsGroups : I<Cards ? AsRoots : AsCards;
				if (Next && (Keep&Layer)) { Next->Handles[I]=MoveTemp(Handles[I]); }
				else { Departing[Bank*Bins+I].Append(Handles[I]); }
			}
		}
	};

	struct FBin
	{
		TArray<FTransform> Transforms;
		TArray<float> Values;
		void Add(const FTransform& Transform, const Geo::PageGroup& Group)
		{
			Transforms.Add(Transform);
			Values.Append(Group.soil.data(),4);
		}
	};

	struct FSlice
	{
		uint64 Key;
		FPage Page;
		uint8 Keep=0;
		int32 First[Bins];
		int32 Length[Bins];
	};

	// A page that could not be laid. It alone stays bare until its ground changes, which asks for it again.
	struct FRefusal
	{
		planet::NodeId Page;
		int32 PatchLevel=0;
		const char* Why="";
		double Miss=0.;
	};

	struct FQuery
	{
		TArray<FRefusal> Refused;
		bool bSift=false; // leave out patches that are no ground, before anything is asked of the rest
		TSharedPtr<const planet::TerrainModel, ESPMode::ThreadSafe> Terrain;
		TArray<FGround> Sources;
		TMap<uint64,FResident> Existing;
		FCardGuard CardGuard;
		TSet<uint64> Changed;
		uint64 TerrainRevision=0;
		int32 Most=0; // so many plants come and go, and as many more go that nothing replaces; 0: all at once
		Geo::Lens Lens;
		double Scale;
		planet::Vec3d Anchor;
		int32 Mode;
		int32 Bank=0;
		bool bShelter;
		TAtomic<bool> Done{false};
		TAtomic<bool> Cancelled{false};

		// Only the worker writes this section. Publish after Done becomes true.
		Geo::PageResult Result=Geo::PageResult::Incomplete;
		TArray<FSlice> Add;
		TArray<FRemoval> Retire;
		TArray<uint64> Left; // changed ground whose plants wait for the next plan
		bool bMore=false;
		FBin Batch[Bins];
		int32 Count=0;
		double Duration=0.,Selection=0.,Farthest=0.;
		FQuery(const Geo::Lens& InLens,double InScale,planet::Vec3d InAnchor,int32 InMode)
			: Lens(InLens), Scale(InScale), Anchor(InAnchor), Mode(InMode)
		{
			bShelter=!FParse::Param(FCommandLine::Get(),TEXT("PriorSedge"))
				&& !FParse::Param(FCommandLine::Get(),TEXT("NoWoodland"))
				&& !FParse::Param(FCommandLine::Get(),TEXT("NoDuff"));
		}

		static uint8 Representation(int32 Scheme, double Range, double FocalScale, uint8 Previous)
		{
			// Whole pages overlap each optical transition. Leave several
			// extra metres for drift, height, crowns and a moving observer.
			const double Margin=34.;
			const double NearM=WholeM() + ((Previous&AsRoots) ? 5. : 0.);
			uint8 Form=0;
			if (Range<NearM) { Form=AsRoots; }
			else if (Scheme==4 || Range < GroupsEndM()*FocalScale+Margin) { Form=AsGroups; }
			if (Scheme==2 && Range > 68.*FocalScale-Margin && Range<CardEndM*FocalScale+Margin)
			{
				Form|=AsCards;
			}
			return Form;
		}

		void Emit(const Geo::Page& Tile,FSlice& Out,uint8 Form)
		{
			const FVector East=PlanetUnreal::Direction(Tile.east);
			const uint64 PageKey=planet::packNodeId(Tile.node);
			const FVector Base=PlanetUnreal::Position(Tile.origin-Anchor);
			for(const auto& Group:Tile.groups)
			{
				const FVector Axis=PlanetUnreal::Direction(planet::toDouble(Group.normal));
				const FQuat Facing=FRotationMatrix::MakeFromZX(Axis,East).ToQuat()*FQuat(FVector::UpVector,Group.spin);
				const FVector Scale3(Group.width,Group.width,Group.height);
				const FVector Location=Base+PlanetUnreal::Position(planet::toDouble(Group.offset));
				const FTransform Transform(Facing,Location,Scale3);
				Out.Page.Bounds+=Location;
				if (Form&AsRoots)
				{
					// The scan pivots in the combined source GLB. Expand
					// without resampling sites as the walker approaches.
					for(const auto& Root:Geo::rootRecipe(Group.type,Group.level))
					{
						const FVector Local=PlanetUnreal::Position(planet::toDouble(Root.offset));
						const FQuat Turn=Facing*FQuat(FVector::UpVector,Root.spin);
						const FVector Size=Scale3*FVector(Root.width,Root.width,Root.height);
						Batch[Direct+Group.type].Add(FTransform(Turn,Transform.TransformPosition(Local),Size),Group);
						++Out.Page.Roots;
					}
				}
				else if (Form&AsGroups)
				{
					Batch[Group.type*8+Group.level-1].Add(Transform,Group);
					++Out.Page.Groups;
				}
				if (Form&AsCards)
				{
					// The screen-facing surface rotates about its planted base.
					// The square plane's bounds contain its entire rotation.
					FBin& Bin=Batch[Cards+Group.type];
					Bin.Add(FTransform(Facing,Location,Scale3*FVector(5.5,5.5,1.)), Group);
					// Stems have a spatially coherent wind phase. Reusing it
					// for visibility and normals causes whole swathes to lean
					// together. Give each rooted card a stable, independent key.
					const uint64 Site=uint64(Group.tile) | (uint64(Group.type)<<8) | (uint64(Group.copy)<<16);
					const uint64 Seed=planet::mix64(PageKey^planet::mix64(Site));
					Bin.Values.Last(1)=float(Seed>>40)*(1.f/16777216.f);
					Bin.Values.Add(Group.level-1.f);
					// Keep the same variant as the camera circles the field.
					const int32 Variant=(5*Group.tile+Group.copy+3*Group.type+int32(Group.spin*11.f))&3;
					const auto& Hull=planet::grass::cards::byView[Group.type][Group.level-1][Variant];
					const auto& Lean=planet::grass::cards::byElevation[Group.type][Group.level-1];
					Bin.Values.Add(float(4*Group.type+Variant));
					Bin.Values.Add(Group.width);
					Bin.Values.Add(Group.height);
					Bin.Values.Append({Hull.bottom,Hull.top,Hull.leftBottom,Hull.rightBottom,
						Hull.leftTop,Hull.rightTop,Lean.k,Lean.pivot});
					++Out.Page.Sheaves;
				}
			}
			Out.Page.Tufts=(Form&(AsRoots|AsGroups))?int32(Tile.rootCount):0;
		}

		// Game thread, after Done. A new horizon tile must not cancel a
		// whole field build. Keep the slices still on their original ground
		// and compact just the affected uploads before assigning ISM handles.
		void Reconcile(const FVisible& Visible,const TMap<uint64,FPage>& Active,bool bMoving)
		{
			TSet<uint64> Held; // (their ground changed again meanwhile: the old plants wait for the next plan. Not in a bank that must be empty for its new origin.)
			int32 Write[Bins]={};
			int32 Kept=0;
			for (FSlice& Slice:Add)
			{
				if (!Supported(Visible,Slice.Page.Identity.Owner) || (Slice.Keep && !Active.Contains(Slice.Key)))
				{
					if (Slice.Keep) { Existing.FindChecked(Slice.Key).Replacement=INDEX_NONE; }
					const FPage* Stands=HoldsPages() ? Active.Find(Slice.Key) : nullptr;
					if (Stands && !(bMoving && Stands->Bank==Bank)) { Held.Add(Slice.Key); }
					continue;
				}
				for (int32 I=0; I<Bins; ++I)
				{
					const int32 Start=Slice.First[I], N=Slice.Length[I];
					if (!N) { continue; }
					if (Write[I]!=Start)
					{
						auto& Packet=Batch[I];
						for (int32 K=0; K<N; ++K)
						{
							Packet.Transforms[Write[I]+K]=Packet.Transforms[Start+K];
						}
						const int32 Stride=Floats(I);
						float* Data=Packet.Values.GetData();
						FMemory::Memmove(Data+Write[I]*Stride,Data+Start*Stride,N*Stride*sizeof(float));
						Slice.First[I]=Write[I];
					}
					Write[I]+=N;
				}
				if (Slice.Keep) { Existing.FindChecked(Slice.Key).Replacement=Kept; }
				if (&Add[Kept]!=&Slice) { Add[Kept]=MoveTemp(Slice); }
				++Kept;
			}
			Add.SetNum(Kept,EAllowShrinking::No);
			Count=0;
			for (int32 I=0; I<Bins; ++I)
			{
				Batch[I].Transforms.SetNum(Write[I],EAllowShrinking::No);
				Batch[I].Values.SetNum(Write[I]*Floats(I),EAllowShrinking::No);
				Count+=Write[I];
			}
			Retire.RemoveAll([&Active,&Held](const FRemoval& Entry){ return !Active.Contains(Entry.Key) || Held.Contains(Entry.Key); });
			for (auto& Entry:Retire) { Entry.Replacement=Existing.FindChecked(Entry.Key).Replacement; }
		}

		static bool Sound(const Geo::PagePatch& Patch)
		{
			const int32 N=Patch.resolution;
			if (N<1 || N>1024 || Patch.vertices.size()!=size_t(N+1)*size_t(N+1) || Patch.node.level>Geo::pageLevel+1) { return false; }
			for (const auto& V:Patch.vertices)
			{
				if (!FMath::IsFinite(V.offset.x+V.offset.y+V.offset.z) || !FMath::IsFinite(V.density+V.pasture+V.forest+V.flow)) { return false; }
			}
			return true;
		}

		Geo::PageResult Run()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFieldPlan);
			if (Cancelled.Load()) { return Geo::PageResult::Incomplete; }
			const auto Start=FPlatformTime::Seconds();
			// Tiles whose growth was left for later (-GrassGroundLater) and that a blade can stand on now. (No page is laid farther out than this,
			// so none is ever asked of a bare tile.)
			TArray<Geo::PagePatch*> Bare;
			for (const auto& Ground:Sources)
			{
				if (!Ground->later || Ground->later->laid.load()) { continue; }
				const double EdgeM=planet::nodeEdgeLengthM(Ground->node,Terrain->radiusM()), NearM=(Mode==2?CardEndM:GroupsEndM())*Scale+80.+1.5*EdgeM;
				if (Mode==4 || planet::length(Ground->origin-Lens.eye)<NearM) { Bare.Add(const_cast<Geo::PagePatch*>(Ground.Get())); }
			}
			if (!Bare.IsEmpty()) { ParallelFor(TEXT("SpaceGrassGround"),Bare.Num(),1,[&](int32 I) { Geo::layGround(*Terrain,*Bare[I]); },EParallelForFlags::BackgroundPriority); }
			static std::atomic<int32> Laid{0};
			static std::atomic<double> Told{-1.e9};
			Laid+=Bare.Num();
			if (!Bare.IsEmpty() && Start-Told.load()>10.) { Told=Start; UE_LOG(LogTemp,Display,TEXT("[field-pages] ground for the grass laid late on %d tiles so far, %d of them now in %.0f ms, of %d in view"),Laid.load(),Bare.Num(),(FPlatformTime::Seconds()-Start)*1000.,Sources.Num()); }
			std::vector<const Geo::PagePatch*> Snapshot;
			Snapshot.reserve(Sources.Num());
			for(const auto& Ground:Sources) { if (!bSift || Sound(*Ground)) { Snapshot.push_back(Ground.Get()); } }
			if (bSift)
			{
				// Four children or none: a page with three of its quarters cannot be laid.
				TMap<uint64,int32> Quarters;
				const auto Parent=[](const planet::NodeId& N) { return planet::packNodeId({N.face,uint8(N.level-1),N.x>>1,N.y>>1}); };
				for (const auto* Each:Snapshot) { if (Each->node.level==Geo::pageLevel+1) { ++Quarters.FindOrAdd(Parent(Each->node)); } }
				std::erase_if(Snapshot,[&](const Geo::PagePatch* Each) { return Each->node.level==Geo::pageLevel+1 && Quarters[Parent(Each->node)]!=4; });
			}
			std::vector<Geo::PageRequest> Wanted;
			const double Reach=(Mode==2?CardEndM:GroupsEndM())*Scale;
			const auto Status=Mode==4
				? Geo::visiblePages(Snapshot,{Lens,1.,.9,planet::kPi/120.,WholeM(),6.},MaxPages,Wanted)
				: Geo::nearbyPages(Snapshot,{Lens.eye,Terrain->radiusM(),Reach+18.,6.},MaxPages,Wanted);
			Selection=FPlatformTime::Seconds()-Start;
			if (Status!=Geo::PageResult::Ready) { return Status; }

			Geo::Page Tile;
			Tile.groups.reserve(3*Geo::pageSide*Geo::pageSide);
			if (Most>0)
			{
				// (What stands on ground that has changed under it counts as nearer.)
				std::stable_sort(Wanted.begin(),Wanted.end(),[this](const Geo::PageRequest& A,const Geo::PageRequest& B)
				{
					const auto Turn=[this](const Geo::PageRequest& R) { return R.distanceM-(Changed.Contains(planet::packNodeId(R.page)) ? 120. : 0.); };
					return Turn(A)<Turn(B);
				});
			}
			int32 Work=0;
			for(const auto& Request:Wanted)
			{
				if (Cancelled.Load()) { return Geo::PageResult::Incomplete; }
				const uint64 Key=planet::packNodeId(Request.page);
				auto* Previous=Existing.Find(Key);
				const uint8 OldForm=Previous ? Previous->Identity.Form : 0;
				uint8 Form=Representation(Mode,Request.distanceM,Scale,OldForm);
				if ((Form&AsCards) && CardGuard.Omit(Request,Lens.eye,Terrain->radiusM(),(OldForm&AsCards)!=0))
				{
					Form=uint8(Form & ~AsCards);
				}
				if (!Form) { continue; }
				const FIdentity Id{planet::packNodeId(Request.source.quadrants[0]->node),Form};
				Farthest=FMath::Max(Farthest,Request.distanceM);
				const uint8 Keep=Previous ? Previous->SharedWith(Id,Bank,Changed.Contains(Key)) : 0;
				if (Previous && Previous->bUnchanged) { continue; }
				if (Most>0 && Work>=Most)
				{
					bMore=true;
					if (Previous) { Previous->bWaits=true; }
					if (Changed.Contains(Key)) { Left.Add(Key); }
					continue;
				}
				const int32 Before=Count;
				const uint8 Build=uint8(Form & ~Keep);
				if (Build && !Geo::buildPage(*Terrain,Request.page,Request.source,Tile,bShelter))
				{
					// (Once this ended the grass of the whole world until the game was started again.)
					Refused.Add({Request.page,Request.source.quadrants[0]->node.level,Tile.why,Tile.miss});
					continue;
				}
				if (Previous) { Previous->bLaidAnew=true; }
				FSlice& Slice=Add.Emplace_GetRef();
				Slice.Key=Key;
				Slice.Keep=Keep;
				if (Keep) { Previous->Replacement=Add.Num()-1; }
				Slice.Page.Identity=Id;
				Slice.Page.Bank=Bank;
				for(int32 I=0; I<Bins; ++I) { Slice.First[I]=Batch[I].Transforms.Num(); }
				if (Build) { Emit(Tile,Slice,Build); }
				for(int32 I=0; I<Bins; ++I)
				{
					Slice.Length[I]=Batch[I].Transforms.Num()-Slice.First[I];
					Count+=Slice.Length[I];
				}
				Work+=Count-Before+(Previous && !Keep ? Previous->Records/2 : 0);
				if (Count>MaxRecords) { return Geo::PageResult::Overflow; }
			}
			int32 Gone=0;
			for (const auto& Item:Existing)
			{
				if (Item.Value.bWaits) { continue; }
				// (Only what goes for good may wait here. A page whose successor is in this plan must go with it, or it stands on underneath and nobody owns its plants any more.)
				if (Most>0 && !Item.Value.bUnchanged && !Item.Value.bLaidAnew)
				{
					if (Gone>=Most) { bMore=true; continue; }
					Gone+=Item.Value.Records;
				}
				if (!Item.Value.bUnchanged) { Retire.Add(FRemoval{Item.Key,Item.Value.Replacement}); }
			}
			return Geo::PageResult::Ready;
		}
	};

	// A material or mesh loaded on first visibility used to flush all pending
	// async work in the same frame as the first dozen Nanite components.
	// Start one request on approach, keep the handle alive across page and
	// bank changes and never wait for it on the game thread.
	static const TCHAR* const Species[]={TEXT("WildGrassVlkhcbxia"),TEXT("RoughMeadowGrassSkfjj"),TEXT("WildGrassVczndjqja")};
	struct FFieldAssets
	{
		TSharedPtr<FStreamableHandle> Request;
		FSoftObjectPath Meshes[GroupCount];
		FSoftObjectPath Materials[UE_ARRAY_COUNT(Species)];
		FSoftObjectPath Plane,Card;
		double Started=0.;
		bool bReady=false;

		bool Start(int32 Mode)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFieldAssets);
			Started=FPlatformTime::Seconds();
			TArray<FSoftObjectPath> Paths;
			Paths.Reserve(GroupCount+5);
			auto Add=[&Paths](const FString& Package)
			{
				const FSoftObjectPath Key(Package+TEXT(".")+FPaths::GetCleanFilename(Package));
				Paths.Add(Key);
				return Key;
			};
			for(int32 I=0;I<GroupCount;++I)
			{
				Meshes[I]=Add(FString::Printf(TEXT("/Game/Planet/GrassPatches/FullField/SM_Field_MS_%s_D%d"),Species[I/8],I%8+1));
			}
			if(Mode!=4)
			{
				for(int32 I=0;I<UE_ARRAY_COUNT(Species);++I)
				{
					// Material for the grouped blades, independent of the ground shader.
					Materials[I]=Add(FString(OldGrass() ? TEXT("/Game/Planet/Growth/MI_Sward27_") : TEXT("/Game/Planet/Growth/MI_Sward42_"))+Species[I]);
				}
			}
			if(Mode==2)
			{
				Plane=Add(TEXT("/Engine/BasicShapes/Plane"));
				Card=Add(TEXT("/Game/Planet/Growth/M_ArdenCard27"));
			}
			Request=UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths));
			return Request.IsValid();
		}
	};

	bool Matches(const Geo::Lens& A,const Geo::Lens& B,int32 Mode)
	{
		if(planet::length(A.eye-B.eye)>(Mode==4?.68:3.5)) { return false; }
		if(Mode!=4) { return true; }
		return planet::dot(A.forward,B.forward)>.99994 && planet::dot(A.right,B.right)>.99994
			&& FMath::Abs(A.tx-B.tx)<.001 && FMath::Abs(A.ty-B.ty)<.001;
	}
}

struct FPlanetFieldStream
{
	using FWork=TSharedPtr<FieldStream::FQuery, ESPMode::ThreadSafe>;
	TMap<uint64,FieldStream::FPage> Active;
	TSet<uint64> Dirty;
	FWork Work;
	FieldStream::FFieldAssets Assets;
	bool bRetryAllCards=false;
	int32 Unready=0, Refusals=0; // plans in a row without a usable answer; pages left out so far
	double NextAsk=0.;
	TOptional<planet::grass::Lens> Published;
	uint64 TerrainRevision=1, PublishedRevision=0;
	planet::Vec3d Anchor;
	double Scale=1.;
	int32 Commits=0;
	int32 Bank=0;

	explicit FPlanetFieldStream(planet::Vec3d At):Anchor(At) {}
	~FPlanetFieldStream() { if(Work) { Work->Cancelled.Store(true); } }
};

void APlanetActor::FieldTerrainChanged(TConstArrayView<uint64> ChangedTiles)
{
	using namespace FieldStream;
	auto& S=*FieldState;
	// A worker can be preparing a different region from the live one.
	// The full-field reference has no finite radius, so keep every change.
	if (FieldMode!=4 && !(S.Published && TouchesWindow(ChangedTiles,S.Published->eye,Model->radiusM()))
		&& !(S.Work && TouchesWindow(ChangedTiles,S.Work->Lens.eye,Model->radiusM()))) { return; }
	++S.TerrainRevision;
	// The worker has immutable snapshots and its own copy of resident
	// identities. Only touch game-thread instance handles here. This runs
	// in the same frame as the exchange, before a replaced slope can leave
	// plants floating above it. All unaffected pages stay resident.
	TArray<FPrimitiveInstanceId> Departing[Banks*Bins];
	for (auto It=S.Active.CreateIterator(); It; ++It)
	{
		FPage& Page=It.Value();
		if (Supported(ShownChunks,Page.Identity.Owner)) { continue; }
		if (HoldsPages()) { S.Dirty.Add(It.Key()); continue; }
		FieldGroups-=Page.Groups;
		FieldRoots-=Page.Roots;
		FieldCards-=Page.Sheaves;
		FieldRootCount-=Page.Tufts;
		Page.RetireTo(nullptr,0,Departing);
		S.Dirty.Remove(It.Key());
		It.RemoveCurrent();
	}
	for (int32 Slot=0; Slot<FieldMeshes.Num(); ++Slot)
	{
		if (!Departing[Slot].IsEmpty())
		{
			FieldMeshes[Slot]->RemoveInstancesById(Departing[Slot],false);
		}
	}
}

void APlanetActor::ResetFieldPages()
{
	FieldState.Reset();
	FieldGround.Reset();
	for(auto& Mesh:FieldMeshes) { if (Mesh) { Mesh->DestroyComponent(); } }
	FieldMeshes.Reset();
	FieldGroups=FieldRoots=FieldCards=0;
	FieldRootCount=0;
	FieldEndM=0.;
}

void APlanetActor::EachFieldPage(TFunctionRef<void(uint64)> Tell) const
{
	if (FieldState) { for (const auto& Entry:FieldState->Active) { Tell(Entry.Key); } }
}

void APlanetActor::InvalidateFieldCut(const FBox& Bounds)
{
	if (!FieldState) { return; }
	// Bounds are in planet coordinates even while two ISM anchors overlap.
	const FBox Query=Bounds.ExpandBy(600.);
	for(const auto& Entry:FieldState->Active)
	{
		if (Entry.Value.Bounds.IsValid && Entry.Value.Bounds.Intersect(Query)) { FieldState->Dirty.Add(Entry.Key); }
	}
	// The worker never dereferences clearing state. Mask against the live
	// landing footprints while committing the returned batches.
}

void APlanetActor::SetFieldParameters(UMaterialInstanceDynamic* Material)
{
	static const FLinearColor Override=[]()
	{
		float Strength=1.f, Grain=1.f, Tone=1.f;
		FParse::Value(FCommandLine::Get(),TEXT("GrassCoverage="),Strength);
		FParse::Value(FCommandLine::Get(),TEXT("GrassGrain="),Grain);
		FParse::Value(FCommandLine::Get(),TEXT("GrassPigment="),Tone);
		return FLinearColor(FMath::Clamp(Strength,.1f,3.f),FMath::Clamp(Grain,0.f,3.f),FMath::Clamp(Tone,.1f,4.f));
	}();
	if (MeadowMask && PastureMask)
	{
		Material->SetTextureParameterValue(TEXT("CanopyMeadow"),MeadowMask.Get());
		Material->SetTextureParameterValue(TEXT("CanopyPasture"),PastureMask.Get());
	}
	Material->SetScalarParameterValue(TEXT("CanopyStrength"),FieldMode==4?0.f:Override.B);
	Material->SetVectorParameterValue(TEXT("MeadowView"),FLinearColor(FieldMode,Override.R,Override.G,Override.B));
}


bool APlanetActor::StreamField()
{
	using namespace FieldStream;
	if (!FieldMode || FieldMode==3 || !Model || !GetWorld()) { return true; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceStreamField);
	auto Fail=[this](const TCHAR* Message)
	{
		UE_LOG(LogTemp,Error,TEXT("[field-pages] %s, returning to native scatter"),Message);
		bFieldFailed=true;
		FieldMode=0;
		bVistaLayerHintDirty=true;
		ResetFieldPages();
		return true;
	};

	// (To see the older grass beside this: what stood when a page had been refused.)
	static const bool bOlder=FParse::Param(FCommandLine::Get(),TEXT("NativeGrass"));
	if (bOlder) { return Fail(TEXT("asked for by -NativeGrass")); }

	// Grass that is on and does not come says so: from 25 December's joint game people were filmed on bare ground for hours, and no line in any log told of it. (Low over ground that is
	// all there; a plan for this neighbourhood counts as laid, even where nothing grows. The first word, and MISSING, are what the rounds look for.)
	static const bool bLensOnly=FParse::Param(FCommandLine::Get(),TEXT("LensGrassOnly"));
	const double Now=FPlatformTime::Seconds();
	const bool bPlanned=FieldState && FieldState->Commits>0 && FieldState->Published && planet::length(FieldState->Published->eye-StreamEyeM)<600.;
	if (bPlanned || bLensOnly || SeenFromM>300. || ShownChunks.IsEmpty() || !WantedChunks.IsEmpty()) { FieldMissingSince=Now; }
	else if (FieldMissingSince<=0.) { FieldMissingSince=Now; }
	else if (Now-FieldMissingSince>20.)
	{
		FieldMissingSince=Now;
		UE_LOG(LogTemp,Error,TEXT("[nature] grass MISSING on %s: on (mode %d), the ground is there, and nothing was planted for 20 s; seen from %.0f m, %s, %d plans so far"),
			*GetName(),FieldMode,SeenFromM,GrassLens ? TEXT("a lens of its own") : TEXT("the player's camera"),FieldState ? FieldState->Commits : 0);
	}

	TOptional<Geo::Lens> View=GrassLens;
	int32 Width=FieldPixels.X;
	if(!View)
	{
		const auto* Controller=GetWorld()->GetFirstPlayerController();
		const auto* Camera=Controller ? Controller->PlayerCameraManager.Get() : nullptr;
		if (!Camera) { return true; }
		int32 Height=0;
		Controller->GetViewportSize(Width,Height);
		if (Width<=0 || Height<=0) { return true; }
		// In a test run the player stands somewhere else at first and is then set down at one place after another. Pages are begun once the view has not jumped for a moment, not for
		// every stop on the way. (Until 25 December such runs got no grass at all without a lens of their own: streets, pads and people were filmed on bare ground. -LensGrassOnly: so again.)
		static const bool bAuto=FParse::Param(FCommandLine::Get(),TEXT("AutoQA"));
		if (bAuto)
		{
			if (bLensOnly) { return true; }
			const planet::Vec3d Eye=ToPlanetM(Camera->GetCameraLocation());
			if (FieldEyeSince<=0. || planet::length(Eye-FieldEyeM)>400.) { FieldEyeSince=Now; }
			FieldEyeM=Eye;
			if (Now-FieldEyeSince<1.5) { return true; }
		}
		const FQuat Q=Camera->GetCameraRotation().Quaternion();
		const auto Unit=[](FVector Axis) { return PlanetUnreal::ToPlanetPosition(Axis*100.); };
		View.Emplace(ToPlanetM(Camera->GetCameraLocation()),Unit(Q.GetAxisX()),Unit(Q.GetAxisY()),Unit(Q.GetAxisZ()),
			double(FMath::Clamp(Camera->GetFOVAngle(),5.f,163.f)),double(Width)/Height);
	}
	// The same focal length ratio in the material drives the continuous
	// blend. Round the geometry budget up, leaving extra room for zoom.
	const double Zoom=FMath::Clamp(double(Width)/FMath::Max(1.,1988.26*View->tx),.5,2.0);
	const double Focal=FMath::CeilToDouble((Zoom-.0002)*10.)*.1;
	if (!FieldState)
	{
		FieldState=MakeShared<FPlanetFieldStream,ESPMode::ThreadSafe>(View->eye);
	}
	auto& S=*FieldState;
	// No finite field beyond even the tallest possible summit. Finish any
	// pending work and retire occupied pages normally before taking this path.
	// Invalidate the published revision so a descent always gets a new plan.
	if (FieldMode!=4 && !S.Work && S.Active.IsEmpty()
		&& planet::length(View->eye)>Model->radiusM()+Model->maxHeightM()+EmptyAltitudeM)
	{
		S.Published=View;
		S.Scale=Focal;
		S.PublishedRevision=0;
		return true;
	}
	auto& Assets=S.Assets;
	if(!Assets.Request && !Assets.Start(FieldMode)) { return Fail(TEXT("field asset request failed")); }
	if(!Assets.bReady)
	{
		if(Assets.Request->WasCanceled()) { return Fail(TEXT("field asset request cancelled")); }
		if(Assets.Request->HasLoadCompleted())
		{
			Assets.bReady=true;
			UE_LOG(LogTemp,Display,TEXT("[field-assets] mode=%d loaded after %.1fms at commit=%d"),
				FieldMode,1000.*(FPlatformTime::Seconds()-Assets.Started),S.Commits);
		}
	}
	auto& Pending=S.Work;
	if (Pending && planet::length(View->eye-Pending->Lens.eye)>1800.)
	{
		Pending->Cancelled.Store(true);
		Pending.Reset();
	}
	if (!Pending)
	{
		if (S.Published && S.PublishedRevision==S.TerrainRevision && S.Dirty.IsEmpty() && Focal==S.Scale &&
			Matches(S.Published.GetValue(),View.GetValue(),FieldMode)) { return true; }
		if (S.Unready && FPlatformTime::Seconds()<S.NextAsk) { return false; }
		int32 Bank=TargetBank(View->eye,S.Anchor,S.Bank);
		// (In parts the last pages of an old origin may still stand when its turn comes again: then the present one serves a little longer.)
		if (InParts() && Bank!=S.Bank)
		{
			for (const auto& Pair:S.Active) { if (Pair.Value.Bank==Bank) { Bank=S.Bank; break; } }
		}
		const bool bRebase=Bank!=S.Bank;
		auto Query=MakeShared<FQuery,ESPMode::ThreadSafe>(View.GetValue(),Focal,bRebase ? View->eye : S.Anchor,FieldMode);
		Query->CardGuard.bBypass=S.bRetryAllCards;
		Query->Bank=Bank;
		Query->Terrain=Model;
		Query->TerrainRevision=S.TerrainRevision;
		if (InParts() && !bVistaFastUpload) { Query->Most=int32(PlantsPerS*FMath::Clamp(double(FApp::GetDeltaTime()),1./60.,.1)); }
		Query->Sources.Reserve(ShownChunks.Num());
		Query->bSift=S.Unready>0;
		int32 Missing=0;
		for (const auto& Visible:ShownChunks)
		{
			if (!Supported(ShownChunks,Visible.Key)) { continue; }
			auto* Found=FieldGround.Find(Visible.Key);
			if (!Found || !*Found) { ++Missing; continue; }
			Query->Sources.Add(*Found);
		}
		if (Missing)
		{
			static double Told=-1.e9;
			if (FPlatformTime::Seconds()-Told>10.) { Told=FPlatformTime::Seconds(); UE_LOG(LogTemp,Warning,TEXT("[field-pages] %d visible tiles without ground for the grass, left out"),Missing); }
			Query->bSift=true;
		}
		if (Query->Sources.IsEmpty()) { return false; }
		Query->Existing.Reserve(S.Active.Num());
		Query->Changed=S.Dirty;
		for (const auto& Pair:S.Active)
		{
			Query->Existing.Add(Pair.Key,FResident{Pair.Value.Identity,Pair.Value.Bank,Pair.Value.Departures(0)});
			// On reversals and in the full-field reference a page can
			// outlive two crossings. Rebuild it before recycling its origin.
			if (bRebase && Pair.Value.Bank==Bank) { Query->Changed.Add(Pair.Key); }
		}
		// (Land and trees run before everything else, and from a fast ship there is always more of them: the grass got no worker until seven seconds after touchdown. One short plan now has its turn among them.)
		static const bool bTurn=FParse::Param(FCommandLine::Get(),TEXT("FlightTiles"));
		Pending=Query;
		UE::Tasks::Launch(UE_SOURCE_LOCATION,[Query]()
		{
			const double Start=FPlatformTime::Seconds();
			Query->Result=Query->Run();
			Query->Duration=FPlatformTime::Seconds()-Start;
			Query->Done.Store(true);
		},bTurn ? UE::Tasks::ETaskPriority::BackgroundHigh : UE::Tasks::ETaskPriority::BackgroundNormal);
		return false;
	}
	if(!Pending->Done.Load()) { return false; }
	const double Start=FPlatformTime::Seconds();
	FQuery& Query=*Pending;
	// Empty windows on a high approach do not depend on resident meshes.
	if (Query.Result==Geo::PageResult::Ready && Query.Count && !Assets.bReady) { return false; }
	// A very late worker result may have used up its measured allowance.
	// Preserve the previous frontier and retry with the ordinary full card
	// selection once, so even a sustained fast approach can make progress.
	if (Query.Result==Geo::PageResult::Ready && planet::length(View->eye-Query.Lens.eye)>Query.CardGuard.SafeTravelM)
	{
		S.bRetryAllCards=true;
		Pending.Reset();
		return false;
	}
	S.bRetryAllCards=false;
	for(auto Key:Query.Changed) { S.Dirty.Remove(Key); }
	for(auto Key:Query.Left) { S.Dirty.Add(Key); }
	if(Query.Result==Geo::PageResult::Overflow) { return Fail(TEXT("field exceeds the geometry budget")); }
	if(Query.Result!=Geo::PageResult::Ready)
	{
		// The grass that stands stays. It is asked again, without the patches that are no ground, first soon and then every two seconds.
		++S.Unready;
		S.NextAsk=FPlatformTime::Seconds()+FMath::Min(2.,.05*(1<<FMath::Min(S.Unready,6)));
		for (auto Key:Query.Changed) { S.Dirty.Add(Key); }
		if (S.Unready<=3 || S.Unready%30==0)
		{
			UE_LOG(LogTemp,Warning,TEXT("[field-pages] plan not usable (%s, %d patches), asked again: %d in a row"),
				Query.Result==Geo::PageResult::Invalid ? TEXT("bad ground") : TEXT("ground not complete"),Query.Sources.Num(),S.Unready);
		}
		Pending.Reset();
		return false;
	}
	S.Unready=0;
	for (const auto& Each:Query.Refused)
	{
		if (++S.Refusals>200) { break; }
		const planet::Vec3d At=planet::nodeCenterDirection(Each.Page);
		UE_LOG(LogTemp,Warning,TEXT("[field-pages] REFUSED page %d at %.5f %.5f, %.0f m from the eye, on a patch of %.0f m: %hs, off by %.5f; it stays bare until its ground changes"),S.Refusals,
			FMath::RadiansToDegrees(FMath::Asin(At.z)),FMath::RadiansToDegrees(FMath::Atan2(At.y,At.x)),planet::length(At*planet::length(Query.Lens.eye)-Query.Lens.eye),
			planet::nodeEdgeLengthM({0,uint8(Each.PatchLevel),0,0},Model->radiusM()),Each.Why,Each.Miss);
	}

	if (Query.TerrainRevision!=S.TerrainRevision) { Query.Reconcile(ShownChunks,S.Active,Query.Bank!=S.Bank); }
	int64 Remain=FieldRoots+FieldGroups+FieldCards;
	for(const auto& Removal:Query.Retire)
	{
		const FPage& Old=S.Active.FindChecked(Removal.Key);
		const uint8 Keep=Removal.Replacement==INDEX_NONE ? 0 : Query.Add[Removal.Replacement].Keep;
		Remain-=Old.Departures(Keep);
	}
	if (Remain+Query.Count>MaxRecords) { return Fail(TEXT("aggregate scene budget exceeded")); }
	if(FieldMeshes.IsEmpty()) { FieldMeshes.SetNum(Banks*Bins); }
	const int32 BaseBin=Query.Bank*Bins;
	const bool bMovingAnchor=Query.Bank!=S.Bank;

	// Resolve every package before retiring any geometry. The renderer owns
	// the assets and instance positions, never the planner or its snapshots.
	const FVector Anchor=PlanetUnreal::Position(Query.Anchor);
	for(int32 I=0; I<Bins; ++I)
	{
		if (Query.Batch[I].Transforms.IsEmpty() || FieldMeshes[BaseBin+I]) { continue; }
		const bool bRoot=I>=Direct && I<Cards, bCard=I>=Cards;
		const int32 Type=bCard ? I-Cards : (bRoot?I-Direct:I/8);
		const FString Suffix=Species[Type];
		const FString Native=TEXT("SM_MS_")+Suffix;
		const int32 Source=CoverMeshes.IndexOfByPredicate([&](const TObjectPtr<UStaticMesh>& Mesh)
		{
			return Mesh && Mesh->GetName()==Native;
		});
		if (Source==INDEX_NONE) { return Fail(TEXT("grass source missing")); }
		UStaticMesh* Mesh=CoverMeshes[Source];
		UMaterialInterface* Override=Understory.FindRef(Source).Get();
		if (bCard)
		{
			Mesh=Cast<UStaticMesh>(Assets.Plane.ResolveObject());
			Override=Cast<UMaterialInterface>(Assets.Card.ResolveObject());
		}
		else if (!bRoot)
		{
			Mesh=Cast<UStaticMesh>(Assets.Meshes[I].ResolveObject());
			if (FieldMode!=4)
			{
				Override=Cast<UMaterialInterface>(Assets.Materials[Type].ResolveObject());
				if (Override && !OldGrass())
				{
					static const FLinearColor Seen=Three(TEXT("-FieldSeen="),FLinearColor(1.35f,.52f,.74f));
					auto* Own=UMaterialInstanceDynamic::Create(Override,this);
					Own->SetVectorParameterValue(TEXT("FieldEnds"),FLinearColor(float(.62*GroupsEndM()),float(GroupsEndM()-8.),0.f));
					Own->SetVectorParameterValue(TEXT("FieldSeen"),Seen);
					// The groups were once lighter than single plants and got a darker, browner leaf for it (install_sward.py: .785 .722 .68). Since then
					// the near grass was given its light and its pale straw, and from 46 m on the field stood brown beside it. So they start from the near
					// plant's own leaf again. (-FieldHue=r,g,b times that: solved against every plant standing by itself to 120 m, 881_13, 881_14 and 899_05. -FieldTall=: a group's short plants count as so much taller, or they are all foot and shade.)
					FLinearColor Leaf,Shape; const UMaterialInterface* Near=Understory.FindRef(Source).Get();
					static const FLinearColor Hue=Three(TEXT("-FieldHue="),FLinearColor(.840f,.879f,.858f));
					static const float Tall=[]() { float V=1.f; FParse::Value(FCommandLine::Get(),TEXT("FieldTall="),V); return FMath::Clamp(V,.5f,4.f); }();
					if (Near && Near->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Chlorophyll")),Leaf) && Override->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Profile")),Shape))
					{
						Own->SetVectorParameterValue(TEXT("Chlorophyll"),Leaf*Hue);
						Own->SetVectorParameterValue(TEXT("Profile"),FLinearColor(Shape.R,Shape.G*Tall,Shape.B,Shape.A));
						UE_LOG(LogTemp,Display,TEXT("[field-pages] %s: leaf %.3f %.3f %.3f, foot %.1f cm, height %.1f cm / %.2f; single plants to %.0f m, groups to %.0f m"),*Suffix,Leaf.R*Hue.R,Leaf.G*Hue.G,Leaf.B*Hue.B,Shape.R,1.f/FMath::Max(Shape.G,1.e-4f),Tall,WholeM(),GroupsEndM());
					}
					else { UE_LOG(LogTemp,Error,TEXT("[field-pages] %s: the near plant's leaf was not found, the groups stay dark"),*Suffix); }
					Override=Own;
				}
			}
		}
		if (!Mesh || !Override || (!bCard && !Mesh->HasValidNaniteData()))
		{
			UE_LOG(LogTemp,Error,TEXT("[field-pages] bin=%d missing mesh=%s or surface=%s"),I,*GetNameSafe(Mesh),*GetNameSafe(Override));
			return Fail(TEXT("invalid grass package"));
		}
		auto* Component=NewObject<UInstancedStaticMeshComponent>(this);
		FieldMeshes[BaseBin+I]=Component;
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetupAttachment(Root);
		Component->SetRelativeLocation(Anchor);
		Component->SetStaticMesh(Mesh);
		if (bCard)
		{
			static const FLinearColor Optics=[]()
			{
				float Gain=.49f, Area=.40f, Spread=1.f;
				FParse::Value(FCommandLine::Get(),TEXT("CardGain="),Gain);
				FParse::Value(FCommandLine::Get(),TEXT("CardArea="),Area);
				FParse::Value(FCommandLine::Get(),TEXT("CardSpread="),Spread);
				const FLinearColor Values(FMath::Clamp(Gain,.05f,2.f),FMath::Clamp(Area,.05f,1.25f),
					FMath::Clamp(Spread,0.f,2.f));
				UE_LOG(LogTemp,Display,TEXT("[field-card] gain=%.4f area=%.4f spread=%.4f"),Values.R,Values.G,Values.B);
				return Values;
			}();
			auto* CardMaterial=UMaterialInstanceDynamic::Create(Override,Component);
			CardMaterial->SetVectorParameterValue(TEXT("CardOptics"),Optics);
			Override=CardMaterial;
		}
		Component->SetMaterial(0,Override);
		Component->SetCollisionProfileName(TEXT("NoCollision"));
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->bAffectDynamicIndirectLighting=false;
		Component->bAffectDistanceFieldLighting=false;
		Component->bCastFarShadow=false;
		Component->bUseAsOccluder=false;
		Component->bEvaluateWorldPositionOffset=bRoot || bCard || FieldMode!=4;
		if (bRoot) { Component->WorldPositionOffsetDisableDistance=2200; }
		if (bCard) { Component->SetBoundsScale(1.45f); }
		Component->SetCullDistances(0,0);
		Component->SetRemoveSwap();
		if (InParts()) { Component->SetUseConservativeBounds(true); } // (or the bounds of a million plants are taken anew at every change)
		Component->SetNumCustomDataFloats(Floats(I));
		Component->RegisterComponent();
	}

	// A page and all of its replacements cross the render-thread boundary
	// together. Stable instance IDs allow ISM swap-removal without repairing
	// every other page's indices. Reused pages have no GPU upload.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFieldCommit);
		TArray<FPrimitiveInstanceId> Departing[Banks*Bins];
		for (const auto& Removal:Query.Retire)
		{
			FPage Prior=S.Active.FindAndRemoveChecked(Removal.Key);
			FieldGroups-=Prior.Groups;
			FieldRoots-=Prior.Roots;
			FieldCards-=Prior.Sheaves;
			FieldRootCount-=Prior.Tufts;
			FSlice* Replacement=Removal.Replacement==INDEX_NONE ? nullptr : &Query.Add[Removal.Replacement];
			Prior.RetireTo(Replacement ? &Replacement->Page : nullptr,Replacement ? Replacement->Keep : 0,Departing);
		}
		int64 Current=0;
		for (int32 Slot=0; Slot<Banks*Bins; ++Slot)
		{
			auto* Component=FieldMeshes[Slot].Get();
			if (!Component) { continue; }
			if (!Departing[Slot].IsEmpty())
			{
				Component->RemoveInstancesById(Departing[Slot],false);
			}
			if (Slot/Bins!=Query.Bank)
			{
				Current+=Component->GetInstanceCount();
				continue;
			}
			if (bMovingAnchor)
			{
				if (Component->GetInstanceCount()) { return Fail(TEXT("field anchor still occupied")); }
				Component->SetRelativeLocation(Anchor);
			}
			const int32 I=Slot-BaseBin;
			auto& Packet=Query.Batch[I];
			if (!Packet.Transforms.IsEmpty())
			{
				ApplyClearingsToTransforms(Anchor,Packet.Transforms,nullptr,false,false);
				const int32 First=Component->GetInstanceCount();
				auto Handles=Component->AddInstancesById(Packet.Transforms,false,false);
				if(Handles.Num()!=Packet.Transforms.Num() || Packet.Values.Num()!=Handles.Num()*Floats(I) ||
					Component->GetInstanceCount()!=First+Handles.Num() ||
					!Component->SetCustomData(First,First+Handles.Num()-1,Packet.Values,false))
				{
					return Fail(TEXT("incomplete ISM update"));
				}
				for(auto& Slice:Query.Add)
				{
					if(Slice.Length[I])
					{
						Slice.Page.Handles[I].Append(Handles.GetData()+Slice.First[I], Slice.Length[I]);
					}
				}
			}
			Current+=Component->GetInstanceCount();
		}
		if(Current!=Remain+Query.Count) { return Fail(TEXT("instance accounting failed")); }
		for(auto& Slice:Query.Add)
		{
			FieldGroups+=Slice.Page.Groups;
			FieldRoots+=Slice.Page.Roots;
			FieldCards+=Slice.Page.Sheaves;
			FieldRootCount+=Slice.Page.Tufts;
			if (!Slice.Keep && Slice.Page.Bounds.IsValid) { Slice.Page.Bounds=Slice.Page.Bounds.ShiftBy(Anchor); }
			if (S.Active.Contains(Slice.Key)) { return Fail(TEXT("a page was laid twice")); }
			S.Active.Add(Slice.Key,MoveTemp(Slice.Page));
		}
		if (Current!=FieldGroups+FieldRoots+FieldCards) { return Fail(TEXT("page accounting failed")); }
	}
	FieldEndM=Query.Farthest;
	S.Anchor=Query.Anchor;
	S.Bank=Query.Bank;
	S.Published=Query.Lens;
	S.Scale=Query.Scale;
	S.PublishedRevision=Query.bMore ? 0 : Query.TerrainRevision; // (0: go on)
	++S.Commits;
	const double Publish=FPlatformTime::Seconds()-Start;
	static const bool bReview=FParse::Param(FCommandLine::Get(),TEXT("TraceFieldCover"));
	if (bReview || S.Commits==1 || Publish>.02)
	{
		UE_LOG(LogTemp,Display,TEXT("[field-pages] mode=%d commit=%d pages=%d add=%d remove=%d groups=%d roots=%d tufts=%lld cards=%d uploaded=%d fieldLast=%.2fm focal=%.2f select=%.2fms build=%.2fms publish=%.2fms"),
			FieldMode,S.Commits,S.Active.Num(),Query.Add.Num(),Query.Retire.Num(),FieldGroups,FieldRoots,FieldRootCount,FieldCards,
			Query.Count,FieldEndM,Query.Scale,Query.Selection*1000.,Query.Duration*1000.,Publish*1000.);
	}
	const bool bMore=Query.bMore;
	const bool bCurrent=!bMore && Query.TerrainRevision==S.TerrainRevision && Matches(Query.Lens,View.GetValue(),FieldMode) && Query.Scale==Focal;
	if (InParts())
	{
		// (Giving back what a plan held takes as long as a small change.)
		UE::Tasks::Launch(UE_SOURCE_LOCATION,[Old=MoveTemp(Pending)]() mutable { Old.Reset(); },UE::Tasks::ETaskPriority::BackgroundLow);
	}
	Pending.Reset();
	// The next part is begun at once, or every second picture would go by without one.
	return bMore ? StreamField() : bCurrent;
}
