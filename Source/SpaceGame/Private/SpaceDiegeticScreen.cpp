#include "SpaceDiegeticScreen.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "ProceduralMeshComponent.h"
#include "RHIUtilities.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "PlanetActor.h"
#include "SpaceInstruments.h"
#include "SpaceMenu.h"
#include "SpacePaint.h"
#include "SpacePanelAim.h"
#include "SpaceSeatLevel.h"
#include "SpaceShip.h"
#include "SpaceUi.h"

namespace
{
	// Star Citizen unified semantic state color language (single source of truth from SpaceUi.h).
	const FLinearColor& ColNominal = SpaceUi::Nominal;
	const FLinearColor& ColActive = SpaceUi::Active;
	const FLinearColor& ColCaution = SpaceUi::Caution;
	const FLinearColor& ColFault = SpaceUi::Fault;
	const FLinearColor& ColOffline = SpaceUi::Offline;
	const FLinearColor& ColBg = SpaceUi::ScreenBg;

	FString SharedLiftCaption(const FSpaceElevatorScreenState& Lift, int32 Landing, bool bReceipt)
	{
		if (Lift.Floors.IsValidIndex(Landing))
		{
			const int32 Target=SpacePanelAim::CallTarget(Lift.Floors.Num(),Landing,Lift.CurrentFloorIdx,Lift.bMoving,false);
			if (Target!=Landing && Lift.Floors.IsValidIndex(Target))
			{
				const FString& Name=Lift.Floors[Target].Label;
				return bReceipt ? FString::Printf(TEXT("Sending lift to %s"),*Name)
					: FString::Printf(TEXT("Send lift to %s"),*Name);
			}
		}
		return bReceipt ? TEXT("Call received") : TEXT("Call lift");
	}

	void RegisterAndDrawButton(
		const FSpacePaint* Paint,
		TArray<FSpaceScreenButton>& OutButtons,
		const float LogicalW,
		const float LogicalH,
		const FString& Id,
		const FString& Label,
		const float X,
		const float Y,
		const float W,
		const float H,
		const FLinearColor& Accent,
		const bool bEnabled,
		const bool bActive,
		const bool bHovered,
		TFunction<void()> OnClick)
	{
		FSpaceScreenButton Btn;
		Btn.Id = Id;
		Btn.Label = Label;
		Btn.RectPx = FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H));
		const float InvW = 1.f / FMath::Max(LogicalW, 1.f);
		const float InvH = 1.f / FMath::Max(LogicalH, 1.f);
		Btn.RectUV = FBox2D(FVector2D(X * InvW, Y * InvH), FVector2D((X + W) * InvW, (Y + H) * InvH));
		Btn.bEnabled = bEnabled;
		Btn.bActive = bActive;
		Btn.OnClick = MoveTemp(OnClick);
		OutButtons.Add(MoveTemp(Btn));

		if (!Paint || !Paint->Canvas)
		{
			return;
		}
		const FLinearColor BaseCol = !bEnabled ? ColOffline : (bHovered ? ColActive : Accent);
		const float FillAlpha = !bEnabled ? 0.08f : (bHovered ? 0.30f : (bActive ? 0.22f : 0.11f));
		const float EdgeAlpha = !bEnabled ? 0.30f : (bHovered ? 0.98f : (bActive ? 0.85f : 0.52f));
		// The blue-white overlay blooms into the letters on a sunlit
		// landing. Keep the pressed key dark with an illuminated rim.
		const bool bLiftKey=Id.StartsWith(TEXT("elev_"));
		Paint->Rect(X, Y, W, H, bLiftKey && bHovered ? FLinearColor(.012f,.048f,.077f,1.f)
			: SpaceUi::Fade(BaseCol, FillAlpha));
		Paint->Frame(X, Y, W, H, SpaceUi::Fade(BaseCol, EdgeAlpha), bHovered ? 2.2f : 1.4f);
		if (bActive || bHovered)
		{
			Paint->Rect(X, Y, 4.f, H, BaseCol);
		}
		float TextSize = FMath::Clamp(H * 0.36f, 13.f, 22.f);
		if (bLiftKey)
		{
			const float Printed=Paint->Measure(Label.ToUpper(),TextSize,FSpacePaint::Bold,80);
			if (Printed>W-24.f) { TextSize=FMath::Max(11.f,TextSize*(W-24.f)/Printed); }
		}
		Paint->Text(
			Label.ToUpper(),
			X + W * 0.5f,
			Y + (H - TextSize) * 0.48f,
			TextSize,
			bEnabled ? (bHovered ? ColActive : SpaceUi::Ink) : ColOffline,
			FSpacePaint::Centre,
			FSpacePaint::Bold,
			80);
	}

	void DrawScreenHeader(
		const FSpacePaint* Paint,
		const float W,
		const FString& Title,
		const FString& BadgeText,
		const FLinearColor& BadgeCol,
		const FString& GlyphName)
	{
		if (!Paint || !Paint->Canvas)
		{
			return;
		}
		Paint->Rect(0.f, 0.f, W, 62.f, FLinearColor(0.016f, 0.040f, 0.058f, 0.98f));
		Paint->Line(0.f, 62.f, W, 62.f, SpaceUi::Fade(BadgeCol, 0.72f), 2.f);
		if (!GlyphName.IsEmpty())
		{
			SpaceUi::Glyph(*Paint, GlyphName, 18.f, 15.f, 32.f, BadgeCol);
		}
		const float TitleX = GlyphName.IsEmpty() ? 20.f : 62.f;
		SpaceUi::Label(*Paint, Title, TitleX, 18.f, 22.f, SpaceUi::Ink);
		const float BadgeW = FMath::Max(Paint->Measure(BadgeText.ToUpper(), 14.f, FSpacePaint::Bold, 80) + 28.f, 110.f);
		const float BX = W - BadgeW - 18.f;
		Paint->Rect(BX, 14.f, BadgeW, 34.f, SpaceUi::Fade(BadgeCol, 0.20f));
		Paint->Frame(BX, 14.f, BadgeW, 34.f, SpaceUi::Fade(BadgeCol, 0.85f), 1.4f);
		Paint->Text(BadgeText.ToUpper(), BX + BadgeW * 0.5f, 22.f, 14.f, BadgeCol, FSpacePaint::Centre, FSpacePaint::Bold, 80);
	}
}

// ============================================================================
// FSpaceDiegeticScreenPool
// ============================================================================

FSpaceDiegeticScreenPool& FSpaceDiegeticScreenPool::Get()
{
	static FSpaceDiegeticScreenPool Instance;
	return Instance;
}

bool FSpaceDiegeticScreenPool::Acquire(
	USpaceDiegeticScreenComponent* Requester,
	const int32 Width,
	const int32 Height,
	const int32 Priority,
	UTextureRenderTarget2D*& OutRT)
{
	OutRT = nullptr;
	if (!Requester || Width <= 0 || Height <= 0)
	{
		return false;
	}

	SequenceClock += 1.0;

	// Prune any stale owners destroyed without calling Release.
	for (FSlot& Slot : Slots)
	{
		if (Slot.bLeased && !Slot.Owner.IsValid())
		{
			Slot.bLeased = false;
			Slot.Priority = 0;
		}
	}

	auto EnsureRTAllocated = [Requester](FSlot& Slot, const int32 W, const int32 H) -> UTextureRenderTarget2D*
	{
		Slot.Width = W;
		Slot.Height = H;
		if (!FApp::CanEverRender() || !Requester->GetWorld())
		{
			return nullptr;
		}
		UTextureRenderTarget2D* RT = Slot.RenderTarget.Get();
		if (!RT || RT->SizeX != W || RT->SizeY != H || RT->GetOuter() != Requester->GetWorld())
		{
			RT = UKismetRenderingLibrary::CreateRenderTarget2D(
				Requester->GetWorld(), W, H, RTF_RGBA8, FLinearColor::Black, false);
			Slot.RenderTarget = RT;
		}
		return RT;
	};

	// 1. Reuse slot already owned by this requester.
	for (FSlot& Slot : Slots)
	{
		if (Slot.bLeased && Slot.Owner.Get() == Requester)
		{
			Slot.Priority = Priority;
			Slot.LastUsedSec = SequenceClock;
			OutRT = EnsureRTAllocated(Slot, Width, Height);
			return true;
		}
	}

	// 2. Claim any free (unleased) slot.
	for (FSlot& Slot : Slots)
	{
		if (!Slot.bLeased)
		{
			Slot.Owner = Requester;
			Slot.Priority = Priority;
			Slot.LastUsedSec = SequenceClock;
			Slot.bLeased = true;
			OutRT = EnsureRTAllocated(Slot, Width, Height);
			return true;
		}
	}

	// 3. Allocate a new slot while under the hard cap (<= 12).
	if (Slots.Num() < MaxConcurrentRTs)
	{
		FSlot& NewSlot = Slots.AddDefaulted_GetRef();
		NewSlot.Owner = Requester;
		NewSlot.Priority = Priority;
		NewSlot.LastUsedSec = SequenceClock;
		NewSlot.bLeased = true;
		OutRT = EnsureRTAllocated(NewSlot, Width, Height);
		return true;
	}

	// 4. Pool at cap: evict the lowest-priority, least-recently-used slot with priority <= Priority.
	int32 VictimIdx = INDEX_NONE;
	for (int32 i = 0; i < Slots.Num(); ++i)
	{
		const FSlot& Cand = Slots[i];
		if (Cand.Priority > Priority)
		{
			continue;
		}
		if (VictimIdx == INDEX_NONE
			|| Cand.Priority < Slots[VictimIdx].Priority
			|| (Cand.Priority == Slots[VictimIdx].Priority && Cand.LastUsedSec < Slots[VictimIdx].LastUsedSec))
		{
			VictimIdx = i;
		}
	}
	if (VictimIdx == INDEX_NONE)
	{
		return false;
	}

	FSlot& Victim = Slots[VictimIdx];
	if (USpaceDiegeticScreenComponent* PrevOwner = Victim.Owner.Get())
	{
		PrevOwner->NotifyPoolEvicted();
	}
	Victim.Owner = Requester;
	Victim.Priority = Priority;
	Victim.LastUsedSec = SequenceClock;
	Victim.bLeased = true;
	OutRT = EnsureRTAllocated(Victim, Width, Height);
	return true;
}

void FSpaceDiegeticScreenPool::Release(const USpaceDiegeticScreenComponent* Owner)
{
	if (!Owner)
	{
		return;
	}
	for (FSlot& Slot : Slots)
	{
		if (Slot.bLeased && Slot.Owner.Get() == Owner)
		{
			Slot.Owner.Reset();
			Slot.bLeased = false;
			Slot.Priority = 0;
		}
	}
}

int32 FSpaceDiegeticScreenPool::ActiveLeaseCount() const
{
	int32 Count = 0;
	for (const FSlot& Slot : Slots)
	{
		if (Slot.bLeased && Slot.Owner.IsValid())
		{
			++Count;
		}
	}
	return Count;
}

void FSpaceDiegeticScreenPool::Reset()
{
	for (FSlot& Slot : Slots)
	{
		if (Slot.bLeased)
		{
			if (USpaceDiegeticScreenComponent* Prev = Slot.Owner.Get())
			{
				Prev->NotifyPoolEvicted();
			}
		}
	}
	Slots.Reset();
	SequenceClock = 0.0;
}

// ============================================================================
// USpaceDiegeticScreenComponent
// ============================================================================

USpaceDiegeticScreenComponent::USpaceDiegeticScreenComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetMobility(EComponentMobility::Movable);
}

void USpaceDiegeticScreenComponent::OnRegister()
{
	Super::OnRegister();
	EnsureDisplayVisual();
}

void USpaceDiegeticScreenComponent::OnComponentDestroyed(const bool bDestroyingHierarchy)
{
	FSpaceDiegeticScreenPool::Get().Release(this);
	ActiveRT = nullptr;
	bHasPoolLease = false;
	DestroyDisplayVisual();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void USpaceDiegeticScreenComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	FSpaceDiegeticScreenPool::Get().Release(this);
	ActiveRT = nullptr;
	bHasPoolLease = false;
	DestroyDisplayVisual();
	Super::EndPlay(EndPlayReason);
}

void USpaceDiegeticScreenComponent::InitializeScreen(
	const FVector2D& InSizeCm,
	const FIntPoint& InResolutionPx,
	const ESpaceDiegeticScreenKind InKind)
{
	SizeCm = FVector2D(FMath::Max(InSizeCm.X, 4.0), FMath::Max(InSizeCm.Y, 4.0));
	ResolutionPx = FIntPoint(FMath::Clamp(InResolutionPx.X, 128, 1024), FMath::Clamp(InResolutionPx.Y, 128, 1024));
	Kind = InKind;
	bDirty = true;
	EnsureDisplayVisual();
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureCustom(FScreenPainter InPainter)
{
	Kind = ESpaceDiegeticScreenKind::Custom;
	CustomPainter = MoveTemp(InPainter);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureShipMfd(
	const int32 InSlotIndex,
	const ESpaceMfdPage InitialPage,
	const FSpaceMfdTelemetry& InitialTelemetry,
	FSpaceMfdCommands InCommands)
{
	Kind = ESpaceDiegeticScreenKind::ShipMfd;
	MfdSlotIndex = InSlotIndex;
	ActiveMfdPage = (InitialPage < ESpaceMfdPage::Count) ? InitialPage : ESpaceMfdPage::Power;
	MfdTelemetry = InitialTelemetry;
	MfdCommands = MoveTemp(InCommands);
	bPowered = MfdTelemetry.bPowerPlantOnline;
	ResolutionPx = FIntPoint(1024, 640);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureElevatorCab(
	const FSpaceElevatorScreenState& State,
	FSpaceElevatorScreenCommands InCommands)
{
	Kind = ESpaceDiegeticScreenKind::ElevatorCab;
	ElevatorState = State;
	ElevatorCommands = MoveTemp(InCommands);
	ResolutionPx = FIntPoint(512, 640);
	bDirty = true;
	RebuildLayoutButtons();
}

FString USpaceDiegeticScreenComponent::LandingPrompt() const
{
	if (Kind!=ESpaceDiegeticScreenKind::ElevatorCall || !ElevatorState.Floors.IsValidIndex(LandingFloor))
	{
		return FString();
	}
	if (ElevatorState.bMoving) { return TEXT("Lift in transit"); }
	if (ElevatorState.CurrentFloorIdx==LandingFloor) { return TEXT("Lift ready    Step inside"); }
	return FString::Printf(TEXT("Call lift to %s"),*ElevatorState.Floors[LandingFloor].Label);
}

FString USpaceDiegeticScreenComponent::LiftAction(bool bReceipt) const
{
	if (Kind==ESpaceDiegeticScreenKind::ElevatorCall)
	{
		if (ElevatorState.Floors.IsValidIndex(LandingFloor))
		{
			return bReceipt ? TEXT("Call received") : LandingPrompt();
		}
		return HoveredId==TEXT("elev_call_cab") ? SharedLiftCaption(ElevatorState,DispatchFloor,bReceipt) : FString();
	}
	if (Kind!=ESpaceDiegeticScreenKind::ElevatorCab) { return {}; }
	if (HoveredId==TEXT("elev_door_hold"))
	{
		if (ElevatorState.bDoorsOpen) { return bReceipt ? TEXT("Closing doors") : TEXT("Close doors"); }
		return bReceipt ? TEXT("Opening doors") : TEXT("Open doors");
	}
	constexpr const TCHAR* Prefix=TEXT("elev_floor_");
	if (HoveredId.StartsWith(Prefix))
	{
		const int32 Index=FCString::Atoi(*HoveredId+FCString::Strlen(Prefix));
		if (ElevatorState.Floors.IsValidIndex(Index))
		{
			const FString& Floor=ElevatorState.Floors[Index].Label;
			return bReceipt ? FString::Printf(TEXT("%s selected"),*Floor) : FString::Printf(TEXT("Go to %s"),*Floor);
		}
	}
	return {};
}

void USpaceDiegeticScreenComponent::ConfigureElevatorCall(
	const FSpaceElevatorScreenState& State,
	FSpaceElevatorScreenCommands InCommands, int32 Landing, int32 SharedLanding)
{
	Kind = ESpaceDiegeticScreenKind::ElevatorCall;
	LandingFloor = Landing;
	DispatchFloor = SharedLanding;
	ElevatorState = State;
	ElevatorCommands = MoveTemp(InCommands);
	ResolutionPx = FIntPoint(384, 512);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureDoorAirlock(
	const FSpaceDoorScreenState& State,
	FSpaceDoorScreenCommands InCommands)
{
	Kind = ESpaceDiegeticScreenKind::DoorAirlock;
	DoorState = State;
	DoorCommands = MoveTemp(InCommands);
	ResolutionPx = FIntPoint(384, 512);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigurePadHangar(
	const FSpacePadScreenState& State,
	FSpacePadScreenCommands InCommands)
{
	Kind = ESpaceDiegeticScreenKind::PadHangar;
	PadState = State;
	PadCommands = MoveTemp(InCommands);
	ResolutionPx = FIntPoint(1024, 640);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureTradeKiosk(FSpaceMenu* InMenu)
{
	Kind = ESpaceDiegeticScreenKind::TradeCivicKiosk;
	BoundMenu = InMenu;
	ResolutionPx = FIntPoint(1024, 640);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::ConfigureShipEngineering(
	const FSpaceEngineeringBayState& State,
	FSpaceEngineeringBayCommands InCommands)
{
	Kind = ESpaceDiegeticScreenKind::ShipEngineering;
	EngineeringState = State;
	EngineeringCommands = MoveTemp(InCommands);
	ResolutionPx = FIntPoint(512, 512);
	bDirty = true;
	RebuildLayoutButtons();
}

void USpaceDiegeticScreenComponent::UpdateMfdTelemetry(const FSpaceMfdTelemetry& NewTelemetry)
{
	MfdTelemetry = NewTelemetry;
	bPowered = MfdTelemetry.bPowerPlantOnline && !MfdTelemetry.bStandby;
	bDirty = true;
	UpdateMaterialEmissive();
}

void USpaceDiegeticScreenComponent::BeginMfdApproach(const FString& Key,const FVector2D& UV)
{
	if (Kind!=ESpaceDiegeticScreenKind::ShipMfd || !bPowered || Key.IsEmpty()) { return; }
	MfdPressedId=Key;
	MfdContactUV=UV;
	MfdApproach01=0.;
	MfdContactAge=-1.;
	// Update on the screen's normal cadence while the hand travels.
	// A completed contact still gets an immediate repaint.
}

void USpaceDiegeticScreenComponent::AdvanceMfdApproach(double Fraction)
{
	if (MfdApproach01<0.) { return; }
	if (!bPowered || Fraction<0.)
	{
		MfdPressedId.Reset();
		MfdApproach01=-1.;
		bDirty=true;
	}
	else { MfdApproach01=FMath::Clamp(Fraction,0.,1.); }
}

void USpaceDiegeticScreenComponent::ShowMfdContact(const FVector2D& UV)
{
	if (Kind != ESpaceDiegeticScreenKind::ShipMfd || !bPowered) { return; }
	MfdContactAge = 0.;
	MfdApproach01 = -1.;
	MfdContactUV = UV;
	bDirty = true;
}

void USpaceDiegeticScreenComponent::SetActiveMfdPage(const ESpaceMfdPage NewPage)
{
	if (NewPage < ESpaceMfdPage::Count && ActiveMfdPage != NewPage)
	{
		ActiveMfdPage = NewPage;
		MfdPressedId.Reset();
		MfdApproach01 = -1.;
		MfdContactAge = -1.;
		bDirty = true;
		RebuildLayoutButtons();
	}
}

void USpaceDiegeticScreenComponent::UpdateElevatorState(const FSpaceElevatorScreenState& NewState)
{
	ElevatorState = NewState;
	bDirty = true;
}

void USpaceDiegeticScreenComponent::UpdateDoorState(const FSpaceDoorScreenState& NewState)
{
	DoorState = NewState;
	bDirty = true;
}

void USpaceDiegeticScreenComponent::UpdatePadState(const FSpacePadScreenState& NewState)
{
	PadState = NewState;
	bDirty = true;
}

void USpaceDiegeticScreenComponent::UpdateEngineeringState(const FSpaceEngineeringBayState& NewState)
{
	EngineeringState = NewState;
	bDirty = true;
}

void USpaceDiegeticScreenComponent::SetPowered(const bool bInPowered)
{
	if (bPowered != bInPowered)
	{
		bPowered = bInPowered;
		if (Kind == ESpaceDiegeticScreenKind::ShipMfd)
		{
			MfdTelemetry.bPowerPlantOnline = bInPowered;
		}
		bDirty = true;
		UpdateMaterialEmissive();
	}
}

void USpaceDiegeticScreenComponent::SetFocused(const bool bInFocused)
{
	if (bFocused != bInFocused)
	{
		bFocused = bInFocused;
		bDirty = true;
	}
}

ESpaceScreenRefreshTier USpaceDiegeticScreenComponent::ComputeRefreshTier(
	const double DistCm,
	const bool bIsFocused,
	const bool bIsCockpitMfd)
{
	if (bIsFocused || (bIsCockpitMfd && DistCm <= 600.0))
	{
		return ESpaceScreenRefreshTier::FocusedOrCockpit;
	}
	if (DistCm <= 2000.0)
	{
		return ESpaceScreenRefreshTier::Nearby;
	}
	return ESpaceScreenRefreshTier::Sleeping;
}

double USpaceDiegeticScreenComponent::RefreshIntervalForTier(const ESpaceScreenRefreshTier Tier)
{
	switch (Tier)
	{
	case ESpaceScreenRefreshTier::FocusedOrCockpit:
		return 0.15; // ~6.7 Hz crisp live cockpit telemetry without saturating render thread
	case ESpaceScreenRefreshTier::Nearby:
		return 0.40; // 2.5 Hz ambient terminals
	default:
		return 0.0;  // 0 Hz (sleeping)
	}
}

void USpaceDiegeticScreenComponent::TickScreen(const double DeltaSeconds, const FVector& ViewerWorldCm)
{
	const double DistCm = FVector::Dist(GetComponentLocation(), ViewerWorldCm);
	const bool bIsMfd = (Kind == ESpaceDiegeticScreenKind::ShipMfd);
	if (bIsMfd && !bPowered && MfdApproach01>=0.) { AdvanceMfdApproach(-1.); }
	if (bIsMfd && MfdContactAge>=0.)
	{
		// Reuse the display's refresh cadence. One final repaint clears
		// the contact even if the pilot looks away immediately.
		MfdContactAge += FMath::Max(DeltaSeconds,0.);
		if (!bPowered || MfdContactAge>.36) { MfdPressedId.Reset(); MfdContactAge = -1.; bDirty = true; }
	}
	const ESpaceScreenRefreshTier NewTier = ComputeRefreshTier(DistCm, bFocused, bIsMfd);
	RefreshTier = NewTier;

	if (NewTier == ESpaceScreenRefreshTier::Sleeping)
	{
		if (bHasPoolLease)
		{
			FSpaceDiegeticScreenPool::Get().Release(this);
			ActiveRT = nullptr;
			bHasPoolLease = false;
			UpdateMaterialEmissive();
		}
		return;
	}

	if (bHasPoolLease && Cast<ASpaceShip>(GetOwner()) && FMath::Abs(FSpaceSeatLevel::Share()/SeatShare-1.f) > .03f) { UpdateMaterialEmissive(); }
	const int32 Priority = (NewTier == ESpaceScreenRefreshTier::FocusedOrCockpit) ? 100 : 50;
	UTextureRenderTarget2D* LeasedRT = nullptr;
	bHasPoolLease = FSpaceDiegeticScreenPool::Get().Acquire(this, ResolutionPx.X, ResolutionPx.Y, Priority, LeasedRT);
	if (LeasedRT != ActiveRT)
	{
		ActiveRT = LeasedRT;
		bDirty = true;
		if (ScreenMaterial && ActiveRT)
		{
			ScreenMaterial->SetTextureParameterValue(TEXT("Picture"), ActiveRT);
		}
	}

	if (!bHasPoolLease)
	{
		return;
	}

	RefreshAccumSec += FMath::Max(DeltaSeconds, 0.0);
	const double Interval = RefreshIntervalForTier(NewTier);
	// Stagger sibling cockpit MFDs across frames so 4+ screens never burst on the exact same frame.
	if (bDirty)
	{
		const uint32 PhaseHash = GetTypeHash(GetFName());
		RefreshAccumSec = Interval > 0.0 ? FMath::Fmod(static_cast<double>(PhaseHash % 7) * 0.021, Interval) : 0.0;
		RenderNow();
	}
	else if (Interval > 0.0 && RefreshAccumSec >= Interval)
	{
		RefreshAccumSec = 0.0;
		// The panel clock already draws between the heavier system snapshots.
		// Use that paint for fresh flight values instead of drawing old numbers.
		// Leave the full update, button feedback and render budget unchanged.
		if (bIsMfd && bPowered && NewTier==ESpaceScreenRefreshTier::FocusedOrCockpit
			&& MfdTelemetry.bWyvernFaceplate && MfdTelemetry.bAtHelm && !MfdTelemetry.bOnGround)
		{
			const auto* Craft=Cast<ASpaceShip>(GetOwner());
			if (IsValid(Craft) && Craft->HasPilot() && !Craft->IsThirdPersonCamera()
				&& !Craft->IsSeatTransitioning() && !Craft->IsLanded() && Craft->IsPowerPlantOnline())
			{
				if (ActiveMfdPage==ESpaceMfdPage::Power)
				{
					MfdTelemetry.SpeedMps=static_cast<float>(Craft->SpeedMps());
				}
				else if (ActiveMfdPage==ESpaceMfdPage::SelfStatus && !MfdTelemetry.Landing.Live)
				{
					if (const auto* Body=Craft->Body(); IsValid(Body))
					{
						const FVector Vertical=Body->UpAt(Craft->GetActorLocation());
						MfdTelemetry.AltitudeM=static_cast<float>(Craft->AltitudeM());
						MfdTelemetry.ClimbMps=static_cast<float>(FVector::DotProduct(Craft->Velocity(),Vertical)*.01);
					}
				}
			}
		}
		RenderNow();
	}
}

bool USpaceDiegeticScreenComponent::IntersectQuadRay(
	const FTransform& QuadWorldTransform,
	const FVector2D& QuadSizeCm,
	const FVector& RayOriginCm,
	const FVector& RayDir,
	FVector2D& OutUV,
	double& OutDistCm,
	const double MaxDistCm)
{
	if (QuadSizeCm.X <= 1.0e-3 || QuadSizeCm.Y <= 1.0e-3)
	{
		return false;
	}
	const FVector SafeDir = RayDir.GetSafeNormal();
	if (SafeDir.IsNearlyZero())
	{
		return false;
	}

	const FVector LocalOrigin = QuadWorldTransform.InverseTransformPosition(RayOriginCm);
	const FVector LocalDir = QuadWorldTransform.InverseTransformVector(SafeDir);

	// Front-face only: ray must travel toward the +X screen surface (LocalDir.X < 0) from in front (LocalOrigin.X >= 0).
	if (LocalDir.X >= -1.0e-5 || LocalOrigin.X < -0.5)
	{
		return false;
	}

	const double T = -LocalOrigin.X / LocalDir.X;
	if (T < 0.0)
	{
		return false;
	}

	const FVector LocalHit = LocalOrigin + LocalDir * T;
	// Viewer facing -X toward +X quad: viewer-left is +Y (U=0), viewer-right is -Y (U=1), matching procedural quad UVs.
	const double U = 0.5 - (LocalHit.Y / QuadSizeCm.X);
	const double V = 0.5 - (LocalHit.Z / QuadSizeCm.Y);
	if (U < 0.0 || U > 1.0 || V < 0.0 || V > 1.0)
	{
		return false;
	}

	const FVector WorldHit = QuadWorldTransform.TransformPosition(LocalHit);
	const double WorldDistCm = FVector::Dist(RayOriginCm, WorldHit);
	if (MaxDistCm > 0.0 && WorldDistCm > MaxDistCm)
	{
		return false;
	}

	OutUV = FVector2D(U, V);
	OutDistCm = WorldDistCm;
	return true;
}

bool USpaceDiegeticScreenComponent::IntersectRay(
	const FVector& RayOriginCm,
	const FVector& RayDir,
	FVector2D& OutUV,
	double& OutDistCm,
	const double MaxDistCm) const
{
	return IntersectQuadRay(GetComponentTransform(), SizeCm, RayOriginCm, RayDir, OutUV, OutDistCm, MaxDistCm);
}

void USpaceDiegeticScreenComponent::HoverAtUV(const FVector2D& UV)
{
	const FVector2D Clamped(FMath::Clamp(UV.X, 0.0, 1.0), FMath::Clamp(UV.Y, 0.0, 1.0));
	CurrentHoverUV = Clamped;
	bHasHover = true;

	if (Kind == ESpaceDiegeticScreenKind::TradeCivicKiosk && BoundMenu && bPowered)
	{
		BoundMenu->Hover(FVector2D(Clamped.X * ResolutionPx.X, Clamped.Y * ResolutionPx.Y));
		bDirty = true;
		return;
	}

	if (CachedButtons.IsEmpty())
	{
		RebuildLayoutButtons();
	}

	FString NextHover;
	if (bPowered)
	{
		for (int32 i = CachedButtons.Num() - 1; i >= 0; --i)
		{
			const FSpaceScreenButton& Btn = CachedButtons[i];
			if (Btn.bEnabled && Btn.RectUV.IsInside(Clamped))
			{
				NextHover = Btn.Id;
				break;
			}
		}
	}

	if (NextHover != HoveredId)
	{
		HoveredId = MoveTemp(NextHover);
		bDirty = true;
	}
	else
	{
		bDirty = true;
	}
}

void USpaceDiegeticScreenComponent::ClearHover()
{
	if (bHasHover || !HoveredId.IsEmpty())
	{
		bHasHover = false;
		HoveredId.Reset();
		bDirty = true;
	}
}

bool USpaceDiegeticScreenComponent::ClickAtUV(const FVector2D& UV, FString* OutClickedButtonId)
{
	if (!bPowered)
	{
		return false;
	}

	const FVector2D Clamped(FMath::Clamp(UV.X, 0.0, 1.0), FMath::Clamp(UV.Y, 0.0, 1.0));
	if (Kind == ESpaceDiegeticScreenKind::TradeCivicKiosk && BoundMenu)
	{
		const bool bHit = BoundMenu->Press(FVector2D(Clamped.X * ResolutionPx.X, Clamped.Y * ResolutionPx.Y));
		if (bHit)
		{
			bDirty = true;
			if (OutClickedButtonId)
			{
				*OutClickedButtonId = TEXT("kiosk_menu_row");
			}
		}
		return bHit;
	}

	if (CachedButtons.IsEmpty() || bDirty)
	{
		RebuildLayoutButtons();
	}

	for (int32 i = CachedButtons.Num() - 1; i >= 0; --i)
	{
		const FSpaceScreenButton& Btn = CachedButtons[i];
		if (Btn.bEnabled && Btn.RectUV.IsInside(Clamped))
		{
			const FString ClickedId = Btn.Id;
			TFunction<void()> Action = Btn.OnClick;
			if (OutClickedButtonId)
			{
				*OutClickedButtonId = ClickedId;
			}
			if (Action)
			{
				Action();
			}
			bDirty = true;
			RebuildLayoutButtons();
			return true;
		}
	}
	return false;
}

void USpaceDiegeticScreenComponent::RebuildLayoutButtons()
{
	CachedButtons.Reset();
	DrawScreenContents(nullptr, CachedButtons);
}

void USpaceDiegeticScreenComponent::RenderNow()
{
	bDirty = false;
	CachedButtons.Reset();

	if (!ActiveRT || !FApp::CanEverRender() || !GetWorld())
	{
		DrawScreenContents(nullptr, CachedButtons);
		return;
	}

	UWorld* World = GetWorld();
	FTextureRenderTargetResource* Resource = ActiveRT->GameThread_GetRenderTargetResource();
	if (!Resource)
	{
		DrawScreenContents(nullptr, CachedButtons);
		return;
	}

	// Batch the entire MFD/terminal into a single deferred FCanvas pass (CDM_DeferDrawing) — identical to
	// ASpaceShip::TickDisplays() — avoiding BeginDrawCanvasToRenderTarget's immediate per-primitive render-pass
	// overhead (which sent 300+ separate Vulkan render passes per screen and cost 35+ ms Game / 100+ ms Render!).
	World->FlushDeferredParameterCollectionInstanceUpdates();
	ENQUEUE_RENDER_COMMAND(SpaceDiegeticBegin)([Resource](FRHICommandListImmediate& RHICmdList)
	{
		Resource->FlushDeferredResourceUpdate(RHICmdList);
	});
	UCanvas* Canvas = World->GetCanvasForRenderingToTarget();
	if (Canvas)
	{
		FCanvas Drawing(Resource, nullptr, World, World->GetFeatureLevel(), FCanvas::CDM_DeferDrawing);
		Canvas->Init(ActiveRT->SizeX, ActiveRT->SizeY, nullptr, &Drawing);
		const float Scale = static_cast<float>(ActiveRT->SizeX) / static_cast<float>(FMath::Max(ResolutionPx.X, 1));
		const FSpacePaint Paint(Canvas, Scale);
		DrawScreenContents(&Paint, CachedButtons);
		if (bHasHover && bPowered)
		{
			DrawCursorOverlay(Paint);
		}
		Drawing.Flush_GameThread(true);
		Canvas->Canvas = nullptr;
		ENQUEUE_RENDER_COMMAND(SpaceDiegeticEnd)([Resource](FRHICommandListImmediate& RHICmdList)
		{
			FRHITexture* RtTex = Resource->GetRenderTargetTexture();
			FRHITexture* SrvTex = Resource->TextureRHI;
			// Match UE 5.8 EndDrawCanvasToRenderTarget. Canvas RDG handles MSAA
			// and may already have returned a shared texture to shader access.
			if (RtTex && SrvTex && !RtTex->GetDesc().IsMultisample())
			{
				TransitionAndCopyTexture(RHICmdList, RtTex, SrvTex, {});
			}
		});
	}
	else
	{
		DrawScreenContents(nullptr, CachedButtons);
	}

	UpdateMaterialEmissive();
}

void USpaceDiegeticScreenComponent::NotifyPoolEvicted()
{
	ActiveRT = nullptr;
	bHasPoolLease = false;
	UpdateMaterialEmissive();
}

FString USpaceDiegeticScreenComponent::FormatDiagnostics(const TCHAR* Tag, const FVector& ViewerWorldCm) const
{
	float ParamBright = -1.f;
	UTexture* ParamPic = nullptr;
	if (ScreenMaterial)
	{
		ScreenMaterial->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Brightness")), ParamBright);
		ScreenMaterial->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Picture")), ParamPic);
	}
	int32 RtW = 0, RtH = 0;
	int32 MaxCh = -1;
	float MeanCh = -1.f;
	if (ActiveRT)
	{
		RtW = ActiveRT->SizeX;
		RtH = ActiveRT->SizeY;
		if (FTextureRenderTargetResource* Res = ActiveRT->GameThread_GetRenderTargetResource())
		{
			// The diagnostics read the shader texture. Bracket the transfer in one
			// render command so the display is readable again before the next draw.
			TArray<FColor> Pixels;
			ENQUEUE_RENDER_COMMAND(SpaceDiegeticReadback)([Res, &Pixels](FRHICommandListImmediate& RHICmdList)
			{
				FRHITexture* Texture = Res->GetShaderResourceTexture();
				if (!Texture || Texture->GetDesc().IsMultisample()) { return; }
				RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
				const FIntRect Rect(FIntPoint::ZeroValue, Texture->GetDesc().Extent);
				RHICmdList.ReadSurfaceData(Texture, Rect, Pixels, FReadSurfaceDataFlags());
				RHICmdList.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
			});
			FlushRenderingCommands();
			if (!Pixels.IsEmpty())
			{
				int64 Sum = 0;
				MaxCh = 0;
				for (const FColor& Px : Pixels)
				{
					const int32 M = FMath::Max3<int32>(Px.R, Px.G, Px.B);
					MaxCh = FMath::Max(MaxCh, M);
					Sum += Px.R + Px.G + Px.B;
				}
				MeanCh = static_cast<float>(Sum) / static_cast<float>(Pixels.Num() * 3);
			}
		}
	}
	const FVector ToViewer = (ViewerWorldCm - GetComponentLocation()).GetSafeNormal();
	const double FrontDot = FVector::DotProduct(GetForwardVector(), ToViewer);
	return FString::Printf(
		TEXT("%s | lease=%d pwr=%d foc=%d mat=%d bright=%.1f picMatch=%d rt=%dx%d rtMean=%.1f rtMax=%d quadVis=%d frontDot=%.3f distM=%.2f"),
		Tag ? Tag : TEXT("mfd"),
		bHasPoolLease ? 1 : 0,
		bPowered ? 1 : 0,
		bFocused ? 1 : 0,
		ScreenMaterial != nullptr ? 1 : 0,
		ParamBright,
		(ParamPic != nullptr && ParamPic == ActiveRT.Get()) ? 1 : 0,
		RtW, RtH, MeanCh, MaxCh,
		(ScreenQuadMesh && ScreenQuadMesh->IsVisible()) ? 1 : 0,
		FrontDot,
		FVector::Dist(ViewerWorldCm, GetComponentLocation()) / 100.0);
}

void USpaceDiegeticScreenComponent::DestroyDisplayVisual()
{
	if (IsValid(ScreenQuadMesh) && !ScreenQuadMesh->IsBeingDestroyed())
	{
		ScreenQuadMesh->DestroyComponent();
	}
	ScreenQuadMesh = nullptr;
	ScreenMaterial = nullptr;
	if (IsValid(StandMesh) && !StandMesh->IsBeingDestroyed()) { StandMesh->DestroyComponent(); }
	StandMesh = nullptr;
}

namespace
{
	/** Straight prisms with flat faces: enough for a bent metal case and its post. */
	struct FStandPart
	{
		TArray<FVector> Points, Normals;
		TArray<int32> Corners;

		void Face(const TArray<FVector>& Loop, const FVector& Out)
		{
			const int32 Base = Points.Num();
			for (const FVector& Point : Loop) { Points.Add(Point); Normals.Add(Out); }
			for (int32 I = 1; I+1 < Loop.Num(); ++I)
			{
				// (Seen from its front a face runs the way the display's own quad does.)
				const bool bTurn = (((Loop[I]-Loop[0])^(Loop[I+1]-Loop[0]))|Out) > 0.;
				Corners.Append({Base, Base+(bTurn ? I+1 : I), Base+(bTurn ? I : I+1)});
			}
		}
		/** A box with its four long edges cut, from A to B along Axis. */
		void Bar(const FVector& A, const FVector& B, const FVector& Side, const double Wide, const double Deep, const double Cut)
		{
			const FVector Axis = (B-A).GetSafeNormal(), Across = (Side-Axis*(Side|Axis)).GetSafeNormal(), Third = Axis^Across;
			const double X = .5*Wide, Y = .5*Deep;
			const FVector2D Ring[8] = {{X-Cut,-Y},{X,-Y+Cut},{X,Y-Cut},{X-Cut,Y},{-X+Cut,Y},{-X,Y-Cut},{-X,-Y+Cut},{-X+Cut,-Y}};
			TArray<FVector> Near, Far;
			for (const FVector2D& P : Ring) { Near.Add(A+Across*P.X+Third*P.Y); Far.Add(B+Across*P.X+Third*P.Y); }
			Face(Near, -Axis);
			Face(Far, Axis);
			for (int32 I = 0; I < 8; ++I)
			{
				const int32 J = (I+1)%8;
				const FVector2D Mid = Ring[I]+Ring[J];
				const FVector2D Edge = Ring[J]-Ring[I];
				FVector2D Out(Edge.Y, -Edge.X);
				if ((Out|Mid) < 0.) { Out *= -1.; }
				Face({Near[I], Near[J], Far[J], Far[I]}, (Across*Out.X+Third*Out.Y).GetSafeNormal());
			}
		}
	};
}

void USpaceDiegeticScreenComponent::AddStand(const double DropCm)
{
	if (StandMesh || !GetOwner() || !GetWorld()) { return; }
	StandMesh = NewObject<UProceduralMeshComponent>(GetOwner());
	if (!StandMesh) { return; }
	StandMesh->SetupAttachment(this);
	StandMesh->SetMobility(EComponentMobility::Movable);
	StandMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StandMesh->SetCanEverAffectNavigation(false);
	StandMesh->bUseAsyncCooking = false;
	StandMesh->SetCullDistance(16000.f);
	StandMesh->RegisterComponent();

	// The glass is at X 0 and looks along +X. Everything else keeps clear of its picture.
	const double W = SizeCm.X*.5, H = SizeCm.Y*.5;
	const FVector X = FVector::XAxisVector, Y = FVector::YAxisVector, Z = FVector::ZAxisVector;
	FStandPart Case, Dark, Mark;
	Case.Bar(-X*9.5, -X*.6, Y, SizeCm.X+13., SizeCm.Y+13., 5.);
	// A raised lip all round.
	for (const double S : {-1., 1.})
	{
		Dark.Bar(FVector(.5, S*(W+2.4), -H-4.6), FVector(.5, S*(W+2.4), H+4.6), Y, 4.2, 3.6, .9);
		Dark.Bar(FVector(.5, -W-.4, S*(H+2.4)), FVector(.5, W+.4, S*(H+2.4)), Z, 4.2, 3.6, .9);
	}
	// The hood keeps the sun off the glass, open at the back for rain.
	Case.Bar(FVector(4.6, -W-7., H+9.4), FVector(4.6, W+7., H+9.4), FVector(1., 0., -.16), 25., 2.4, .8);
	for (const double S : {-1., 1.}) { Dark.Bar(FVector(-6.5, S*(W+4.6), H+4.), FVector(-1.5, S*(W+4.6), H+9.), Y, 2.6, 3.4, .6); }
	// Post, collar, foot and its four bolts.
	Dark.Bar(FVector(-10.5, 0., -DropCm+3.), FVector(-10.5, 0., H*.45), Y, 17., 9.5, 2.4);
	Case.Bar(FVector(-10.5, 0., -DropCm+3.), FVector(-10.5, 0., -DropCm+17.), Y, 25., 17., 3.);
	Dark.Bar(FVector(-10.5, 0., -DropCm-4.), FVector(-10.5, 0., -DropCm+4.), Y, 54., 40., 6.);
	for (const double A : {-1., 1.}) for (const double B : {-1., 1.})
	{
		const FVector At(-10.5+B*14., A*21., -DropCm+4.);
		Case.Bar(At, At+Z*1.6, Y, 4., 4., 1.2);
	}
	// Cable down the back, and a coloured band to find it by.
	Dark.Bar(FVector(-17., 5., -DropCm+10.), FVector(-17., 5., -H*.35), Y, 2.4, 2.4, .7);
	Mark.Bar(FVector(-10.5, 0., -DropCm+30.), FVector(-10.5, 0., -DropCm+36.), Y, 17.8, 10.3, 2.5);

	const TCHAR* const Coat[] = {TEXT("MI_PBR_SCInt_WallSlate"), TEXT("MI_PBR_SCInt_StructuralRib"), TEXT("MI_PBR_HazardYellow")};
	const FStandPart* const Parts[] = {&Case, &Dark, &Mark};
	for (int32 I = 0; I < 3; ++I)
	{
		StandMesh->CreateMeshSection_LinearColor(I, Parts[I]->Points, Parts[I]->Corners, Parts[I]->Normals, TArray<FVector2D>(), TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false, false);
		if (UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/Materials/PBR/Instances/%s.%s"), Coat[I], Coat[I])))
		{
			StandMesh->SetMaterial(I, Paint);
		}
	}
}

void USpaceDiegeticScreenComponent::EnsureDisplayVisual()
{
	if (!GetOwner() || !GetWorld() || IsBeingDestroyed())
	{
		return;
	}
	if (!ScreenQuadMesh)
	{
		ScreenQuadMesh = NewObject<UProceduralMeshComponent>(GetOwner());
		if (!ScreenQuadMesh)
		{
			return;
		}
		ScreenQuadMesh->SetupAttachment(this);
		ScreenQuadMesh->SetMobility(EComponentMobility::Movable);
		ScreenQuadMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ScreenQuadMesh->SetCastShadow(false);
		ScreenQuadMesh->SetCanEverAffectNavigation(false);
		ScreenQuadMesh->bUseAsyncCooking = false;
		ScreenQuadMesh->bAffectDynamicIndirectLighting = false;
		ScreenQuadMesh->bAffectDistanceFieldLighting = false;
		ScreenQuadMesh->RegisterComponent();

		UMaterialInterface* BaseMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Ships/Wyvern/M_display.M_display"));
		if (!BaseMat)
		{
			BaseMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/Ships/M_ShipDisplayMaster.M_ShipDisplayMaster"));
		}
		if (BaseMat)
		{
			ScreenMaterial = UMaterialInstanceDynamic::Create(BaseMat, ScreenQuadMesh);
		}
	}

	if (ScreenQuadMesh)
	{
		// Exact 4-vertex quad facing +X (viewer stands at +X looking along -X with Up = +Z).
		// In Unreal's left-handed frame, viewer-left is +Y (U=0), viewer-right is -Y (U=1),
		// top is +Z (V=0), bottom is -Z (V=1). Triangles (0,1,2) & (0,2,3) match PlanetCubeSphere
		// Face 0 (+X) / PlanetChunkMesh verified front-facing CCW order so text is never mirrored or rotated.
		const double HalfW = SizeCm.X * 0.5;
		const double HalfH = SizeCm.Y * 0.5;
		const TArray<FVector> Vertices = {
			FVector(0.0,  HalfW, -HalfH), // 0: bottom-left  (U=0, V=1)
			FVector(0.0, -HalfW, -HalfH), // 1: bottom-right (U=1, V=1)
			FVector(0.0, -HalfW,  HalfH), // 2: top-right    (U=1, V=0)
			FVector(0.0,  HalfW,  HalfH), // 3: top-left     (U=0, V=0)
		};
		const TArray<int32> Triangles = {0, 1, 2, 0, 2, 3};
		const TArray<FVector> Normals = {
			FVector(1.0, 0.0, 0.0),
			FVector(1.0, 0.0, 0.0),
			FVector(1.0, 0.0, 0.0),
			FVector(1.0, 0.0, 0.0),
		};
		const TArray<FVector2D> UVs = {
			FVector2D(0.0, 1.0),
			FVector2D(1.0, 1.0),
			FVector2D(1.0, 0.0),
			FVector2D(0.0, 0.0),
		};
		const TArray<FLinearColor> Colors = {
			FLinearColor::White,
			FLinearColor::White,
			FLinearColor::White,
			FLinearColor::White,
		};
		const TArray<FProcMeshTangent> NoTangents;
		ScreenQuadMesh->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs, Colors, NoTangents, false, false);
		if (ScreenMaterial)
		{
			ScreenQuadMesh->SetMaterial(0, ScreenMaterial);
		}
	}
	UpdateMaterialEmissive();
}

void USpaceDiegeticScreenComponent::UpdateMaterialEmissive()
{
	if (!ScreenMaterial)
	{
		return;
	}
	// Sleeping (unleased) screens go 0 nits. Unpowered screens use dim standby luminance so dark-glass
	// "SYSTEM OFFLINE // NO POWER" diagnostics remain subtly readable beside powered terminals.
	// Powered cockpit ShipMFDs use sunlight-readable avionics luminance (9500 nits) so telemetry
	// remains razor-sharp in bright daylight cockpits as well as dark/interior bays.
	// (Those on a ship go down with the light outside: SpaceSeatLevel.h.)
	SeatShare = bHasPoolLease && Cast<ASpaceShip>(GetOwner()) ? FSpaceSeatLevel::Share() : 1.f;
	const float Nits = SeatShare * (!bHasPoolLease
		? 0.0f
		: (!bPowered
			? 950.f
			: (Kind == ESpaceDiegeticScreenKind::ShipMfd ? 9500.f : 2200.f)));
	ScreenMaterial->SetScalarParameterValue(TEXT("Brightness"), Nits);
	if (ActiveRT)
	{
		ScreenMaterial->SetTextureParameterValue(TEXT("Picture"), ActiveRT);
	}
}

void USpaceDiegeticScreenComponent::DrawCursorOverlay(const FSpacePaint& Paint) const
{
	if (!Paint.Canvas)
	{
		return;
	}
	// The pilot has one live, screen-centred reticle in InstrumentCursor.
	// The texture's hover point changes only on entry to a key or on tap.
	// Keep the texture cursor for on-foot use and other displays.
	if (Kind == ESpaceDiegeticScreenKind::ShipMfd && MfdTelemetry.bWyvernFaceplate)
	{
		const ASpaceShip* Ship = Cast<ASpaceShip>(GetOwner());
		if (Ship && Ship->HasPilot() && Ship->IsInspectingDash()
			&& Ship->CockpitMfd(Ship->FocusedCockpitMfd()) == this)
		{
			return;
		}
	}
	const float CX = static_cast<float>(CurrentHoverUV.X) * static_cast<float>(ResolutionPx.X);
	const float CY = static_cast<float>(CurrentHoverUV.Y) * static_cast<float>(ResolutionPx.Y);
	const FLinearColor RetCol = HoveredId.IsEmpty() ? ColNominal : ColActive;
	Paint.Arc(CX, CY, 11.f, RetCol, 1.8f);
	Paint.Disc(CX, CY, 2.8f, RetCol);
	Paint.Line(CX - 17.f, CY, CX - 12.f, CY, RetCol, 1.5f);
	Paint.Line(CX + 12.f, CY, CX + 17.f, CY, RetCol, 1.5f);
	Paint.Line(CX, CY - 17.f, CX, CY - 12.f, RetCol, 1.5f);
	Paint.Line(CX, CY + 12.f, CX, CY + 17.f, RetCol, 1.5f);
}

void USpaceDiegeticScreenComponent::DrawScreenContents(const FSpacePaint* Paint, TArray<FSpaceScreenButton>& OutButtons)
{
	const float W = static_cast<float>(ResolutionPx.X);
	const float H = static_cast<float>(ResolutionPx.Y);

	if (Paint && Paint->Canvas)
	{
		Paint->Rect(0.f, 0.f, W, H, ColBg);
	}

	// Physical unpowered state: near-black glass with dim offline readout & zero active controls.
	if (!bPowered)
	{
		if (Paint && Paint->Canvas)
		{
			Paint->Rect(0.f, 0.f, W, H, FLinearColor(0.002f, 0.004f, 0.007f, 1.0f));
			Paint->Frame(14.f, 14.f, W - 28.f, H - 28.f, SpaceUi::Fade(ColOffline, 0.68f), 2.0f);
			const float FontSize = FMath::Clamp(W * 0.036f, 13.f, 20.f);
			const bool bWaits = Kind == ESpaceDiegeticScreenKind::ShipMfd && MfdTelemetry.bStandby && MfdTelemetry.bPowerPlantOnline;
			const FString OfflineMsg = bWaits ? TEXT("STANDBY") : TEXT("SYSTEM OFFLINE // NO POWER");
			const float MeasuredW = Paint->Measure(OfflineMsg, FontSize, FSpacePaint::Bold, 140);
			const float PillW = FMath::Clamp(MeasuredW + 44.f, 240.f, W - 44.f);
			const float PillH = 74.f;
			const float PillX = (W - PillW) * 0.5f;
			const float PillY = (H - PillH) * 0.5f;
			Paint->Rect(PillX, PillY, PillW, PillH, SpaceUi::Fade(ColOffline, 0.16f));
			Paint->Frame(PillX, PillY, PillW, PillH, SpaceUi::Fade(ColOffline, 0.78f), 1.6f);
			SpaceUi::Label(*Paint, OfflineMsg, W * 0.5f, PillY + (PillH - FontSize) * 0.45f, FontSize,
				FLinearColor(0.48f, 0.54f, 0.62f, 0.94f), FSpacePaint::Centre);
		}
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::Custom && CustomPainter)
	{
		CustomPainter(Paint, HoveredId, OutButtons);
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::ShipMfd)
	{
		SpaceInstruments::RenderInteractiveMfd(
			Paint,
			ActiveMfdPage,
			MfdTelemetry,
			MfdCommands,
			HoveredId,
			[this](const ESpaceMfdPage NextPage) { SetActiveMfdPage(NextPage); },
			OutButtons);
		if (Paint && Paint->Canvas && MfdTelemetry.bWyvernFaceplate && !MfdPressedId.IsEmpty())
		{
			// Keep the reply around the label, where the gloved hand
			// cannot cover it. A page change must never flash whichever
			// new key happens to occupy the old screen position.
			for (const FSpaceScreenButton& Key : OutButtons)
			{
				if (Key.Id!=MfdPressedId || !Key.RectUV.IsInside(MfdContactUV)) { continue; }
				const float X0=static_cast<float>(Key.RectPx.Min.X)+6.f;
				const float X1=static_cast<float>(Key.RectPx.Max.X)-6.f;
				const float Top=static_cast<float>(Key.RectPx.Min.Y)+3.f;
				const float Base=static_cast<float>(Key.RectPx.Max.Y)-6.f;
				if (X1<=X0 || Base<Top+12.f) { break; }
				const bool bMet=MfdContactAge>=0.;
				const float FadeOut=bMet ? 1.f-FMath::SmoothStep(.05f,.36f,static_cast<float>(MfdContactAge)) : 0.f;
				const float Progress=bMet ? FadeOut : FMath::SmoothStep(.0f,1.f,static_cast<float>(MfdApproach01));
				const FLinearColor Ink=bMet ? FLinearColor(.055f,.74f,.386f,FadeOut) : FLinearColor(.067f,.375f,.61f);
				const float Span=(X1-X0)*.5f*Progress;
				if (Span>1.f)
				{
					for (const float At : {X0,X1-Span})
					{
						Paint->Rect(At,Base,Span,3.f,Ink);
						if (bMet) { Paint->Rect(At,Top,Span,3.f,Ink); }
					}
				}
				break;
			}
		}
		else if (Paint && Paint->Canvas && MfdContactAge>=0. && !MfdTelemetry.bWyvernFaceplate)
		{
			const float Age = static_cast<float>(MfdContactAge/.36);
			const float X = static_cast<float>(MfdContactUV.X)*W;
			const float Y = static_cast<float>(MfdContactUV.Y)*H;
			const float R = 16.f + 25.f*Age;
			const FLinearColor Tint(.42f,.92f,1.f,.86f*(1.f-Age));
			for (int32 I=0; I<4; ++I)
			{
				const float StartAngle = I*90.f + 9.f;
				Paint->Arc(X,Y,R,Tint,3.8f,StartAngle,StartAngle+72.f);
			}
		}
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::ElevatorCab)
	{
		const FString Badge = ElevatorState.bMoving
			? (ElevatorState.DirectionSign >= 0 ? TEXT("ASCENDING") : TEXT("DESCENDING"))
			: (ElevatorState.bDoorsOpen ? TEXT("DOORS OPEN") : TEXT("READY"));
		DrawScreenHeader(Paint, W, ElevatorState.ShaftTitle, Badge, ElevatorState.bMoving ? ColCaution : ColNominal, TEXT("elevator"));

		if (Paint && Paint->Canvas && ElevatorState.Floors.IsValidIndex(ElevatorState.CurrentFloorIdx))
		{
			const auto& Cur = ElevatorState.Floors[ElevatorState.CurrentFloorIdx];
			SpaceUi::Card(*Paint, 18.f, 76.f, W - 36.f, 64.f, ColNominal);
			SpaceUi::Label(*Paint, TEXT("CURRENT DECK"), 32.f, 84.f, 12.f, SpaceUi::InkDim);
			Paint->Text(
				FString::Printf(TEXT("%s  (%+.0f M)"), *Cur.Label.ToUpper(), Cur.ElevationM),
				32.f, 104.f, 20.f, ColActive, FSpacePaint::Left, FSpacePaint::Bold);
		}

		const int32 FloorCount = ElevatorState.Floors.Num();
		const int32 Cols = FloorCount > 4 ? 2 : 1;
		const float GridTop = 156.f;
		const float GridBottom = H - 88.f;
		const int32 Rows = FMath::Max(1, (FloorCount + Cols - 1) / Cols);
		const float Gap = 12.f;
		const float CellW = (W - 36.f - Gap * (Cols - 1)) / static_cast<float>(Cols);
		const float CellH = FMath::Clamp((GridBottom - GridTop - Gap * (Rows - 1)) / static_cast<float>(Rows), 44.f, 76.f);

		for (int32 i = 0; i < FloorCount; ++i)
		{
			const int32 Row = i / Cols;
			const int32 Col = i % Cols;
			const float BX = 18.f + Col * (CellW + Gap);
			const float BY = GridTop + Row * (CellH + Gap);
			const bool bIsCur = (i == ElevatorState.CurrentFloorIdx);
			const bool bIsTgt = (ElevatorState.bMoving && i == ElevatorState.TargetFloorIdx);
			const FString BtnId = FString::Printf(TEXT("elev_floor_%d"), i);
			const FString Label = FString::Printf(TEXT("%s (%+.0fM)"), *ElevatorState.Floors[i].Label, ElevatorState.Floors[i].ElevationM);
			const FLinearColor Accent = bIsTgt ? ColCaution : (bIsCur ? SpaceUi::Green : ColNominal);
			RegisterAndDrawButton(
				Paint, OutButtons, W, H, BtnId, Label, BX, BY, CellW, CellH, Accent, true, bIsCur || bIsTgt,
				HoveredId == BtnId,
				[this, i]()
				{
					if (ElevatorCommands.SelectFloor)
					{
						ElevatorCommands.SelectFloor(i);
					}
				});
		}

		const FString HoldId = TEXT("elev_door_hold");
		RegisterAndDrawButton(
			Paint, OutButtons, W, H, HoldId,
			ElevatorState.bDoorsOpen ? TEXT("CLOSE DOORS") : TEXT("OPEN DOORS"),
			18.f, H - 72.f, W - 36.f, 52.f, ColCaution, !ElevatorState.bMoving, ElevatorState.bDoorsOpen,
			HoveredId == HoldId,
			[this]()
			{
				if (ElevatorCommands.ToggleDoorHold)
				{
					ElevatorCommands.ToggleDoorHold();
				}
			});
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::ElevatorCall)
	{
		DrawScreenHeader(Paint, W, ElevatorState.ShaftTitle, ElevatorState.bMoving ? TEXT("IN TRANSIT") : TEXT("STANDBY"),
			ElevatorState.bMoving ? ColCaution : ColNominal, TEXT("elevator"));
		if (Paint && Paint->Canvas && ElevatorState.Floors.IsValidIndex(ElevatorState.CurrentFloorIdx))
		{
			SpaceUi::Card(*Paint, 18.f, 84.f, W - 36.f, 96.f, ColNominal);
			SpaceUi::Label(*Paint, TEXT("CAB LOCATION"), 32.f, 98.f, 13.f, SpaceUi::InkDim);
			Paint->Text(ElevatorState.Floors[ElevatorState.CurrentFloorIdx].Label.ToUpper(),
				32.f, 126.f, 24.f, ColActive, FSpacePaint::Left, FSpacePaint::Bold);
		}
		const bool bDedicated = ElevatorState.Floors.IsValidIndex(LandingFloor);
		const bool bWaiting = bDedicated && !ElevatorState.bMoving && ElevatorState.CurrentFloorIdx==LandingFloor;
		const bool bCalling = bDedicated && ElevatorState.bMoving;
		const FString CallId = TEXT("elev_call_cab");
		const FString Action = bWaiting ? TEXT("STEP INSIDE") : bCalling ? TEXT("IN TRANSIT")
			: bDedicated ? TEXT("CALL LIFT") : SharedLiftCaption(ElevatorState,DispatchFloor,false);
		RegisterAndDrawButton(
			Paint, OutButtons, W, H, CallId, Action,
			24.f, H * 0.52f, W - 48.f, 96.f, ColNominal, !bWaiting && !bCalling, ElevatorState.bMoving,
			HoveredId == CallId,
			[this]()
			{
				if (ElevatorCommands.CallCab)
				{
					ElevatorCommands.CallCab();
				}
			});
		// A single physical plate has only one action. The whole illuminated
		// surface responds, including the area over the location indicator.
		if (bDedicated && !OutButtons.IsEmpty())
		{
			OutButtons.Last().RectUV = FBox2D(FVector2D(-.001,-.001),FVector2D(1.001,1.001));
		}
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::DoorAirlock)
	{
		const FString Badge = DoorState.bLocked ? TEXT("LOCKED") : (DoorState.bOpen ? TEXT("OPEN") : TEXT("SEALED"));
		const FLinearColor BadgeCol = DoorState.bLocked ? ColFault : (DoorState.bOpen ? SpaceUi::Green : ColNominal);
		DrawScreenHeader(Paint, W, DoorState.DoorTitle, Badge, BadgeCol, TEXT("lock"));

		if (Paint && Paint->Canvas)
		{
			SpaceUi::Card(*Paint, 18.f, 78.f, W - 36.f, 74.f, BadgeCol);
			SpaceUi::Label(*Paint, DoorState.bIsAirlock ? TEXT("CHAMBER PRESSURE") : TEXT("DOOR ACTUATOR"), 32.f, 88.f, 12.f, SpaceUi::InkDim);
			Paint->Text(
				DoorState.bIsAirlock
					? FString::Printf(TEXT("%.1f KPA"), DoorState.PressureKpa)
					: (DoorState.bOpen ? TEXT("RETRACTED") : TEXT("CLOSED")),
				32.f, 112.f, 22.f, ColActive, FSpacePaint::Left, FSpacePaint::Bold);
		}

		const FString OpenId = TEXT("door_toggle_open");
		RegisterAndDrawButton(
			Paint, OutButtons, W, H, OpenId, DoorState.bOpen ? TEXT("CLOSE DOOR") : TEXT("OPEN DOOR"),
			20.f, 174.f, W - 40.f, 78.f, ColNominal, !DoorState.bLocked, DoorState.bOpen,
			HoveredId == OpenId,
			[this]()
			{
				if (DoorCommands.SetOpen)
				{
					DoorCommands.SetOpen(!DoorState.bOpen);
				}
			});

		const FString LockId = TEXT("door_toggle_lock");
		RegisterAndDrawButton(
			Paint, OutButtons, W, H, LockId, DoorState.bLocked ? TEXT("UNLOCK PANEL") : TEXT("ENGAGE LOCK"),
			20.f, 270.f, W - 40.f, 72.f, DoorState.bLocked ? ColFault : ColCaution, true, DoorState.bLocked,
			HoveredId == LockId,
			[this]()
			{
				if (DoorCommands.SetLocked)
				{
					DoorCommands.SetLocked(!DoorState.bLocked);
				}
			});

		if (DoorState.bIsAirlock)
		{
			const FString CycleId = TEXT("door_cycle_airlock");
			RegisterAndDrawButton(
				Paint, OutButtons, W, H, CycleId, TEXT("CYCLE AIRLOCK"),
				20.f, 360.f, W - 40.f, 74.f, ColCaution, !DoorState.bLocked, false,
				HoveredId == CycleId,
				[this]()
				{
					if (DoorCommands.CycleAirlock)
					{
						DoorCommands.CycleAirlock();
					}
				});
		}
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::PadHangar)
	{
		DrawScreenHeader(Paint, W, FString::Printf(TEXT("%s // %s"), *PadState.SiteTitle, *PadState.PadName),
			PadState.bShipDocked ? TEXT("BERTH OCCUPIED") : TEXT("PAD CLEAR"),
			PadState.bShipDocked ? SpaceUi::Green : ColNominal, TEXT("yard"));

		if (Paint && Paint->Canvas)
		{
			SpaceUi::Card(*Paint, 24.f, 84.f, 460.f, 290.f, ColNominal);
			SpaceUi::Label(*Paint, TEXT("ASSIGNED VESSEL"), 42.f, 100.f, 14.f, SpaceUi::InkDim);
			Paint->Text(PadState.bShipDocked ? PadState.DockedShipName.ToUpper() : TEXT("NO VESSEL ON PAD"),
				42.f, 126.f, 28.f, ColActive, FSpacePaint::Left, FSpacePaint::Bold);

			SpaceUi::Label(*Paint, FString::Printf(TEXT("FUEL  %.0f%%"), PadState.Fuel01 * 100.f), 42.f, 184.f, 14.f, ColNominal);
			SpaceUi::Meter(*Paint, 42.f, 208.f, 420.f, 14.f, PadState.Fuel01, ColNominal, 20);
			SpaceUi::Label(*Paint, FString::Printf(TEXT("HULL  %.0f%%"), PadState.Hull01 * 100.f), 42.f, 240.f, 14.f, SpaceUi::Health(PadState.Hull01));
			SpaceUi::Meter(*Paint, 42.f, 264.f, 420.f, 14.f, PadState.Hull01, SpaceUi::Health(PadState.Hull01), 20);
			SpaceUi::Label(*Paint, FString::Printf(TEXT("ORDNANCE  %.0f%%"), PadState.Ammo01 * 100.f), 42.f, 296.f, 14.f, ColCaution);
			SpaceUi::Meter(*Paint, 42.f, 320.f, 420.f, 14.f, PadState.Ammo01, ColCaution, 20);
		}

		const float RX = 516.f;
		const float RW = W - RX - 24.f;
		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("pad_refuel"), TEXT("REFUEL TANKS"),
			RX, 84.f, RW, 74.f, ColNominal, PadState.bShipDocked, false, HoveredId == TEXT("pad_refuel"),
			[this]() { if (PadCommands.Refuel) { PadCommands.Refuel(); } });
		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("pad_repair"), TEXT("REPAIR HULL & BAYS"),
			RX, 174.f, RW, 74.f, SpaceUi::Green, PadState.bShipDocked, false, HoveredId == TEXT("pad_repair"),
			[this]() { if (PadCommands.RepairHull) { PadCommands.RepairHull(); } });
		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("pad_rearm"), TEXT("REARM ORDNANCE"),
			RX, 264.f, RW, 74.f, ColCaution, PadState.bShipDocked, false, HoveredId == TEXT("pad_rearm"),
			[this]() { if (PadCommands.Rearm) { PadCommands.Rearm(); } });
		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("pad_summon"),
			PadState.bShipDocked ? TEXT("STORE VESSEL") : TEXT("RETRIEVE VESSEL"),
			24.f, 410.f, W - 48.f, 76.f, ColNominal, true, false, HoveredId == TEXT("pad_summon"),
			[this]() { if (PadCommands.SummonOrStoreShip) { PadCommands.SummonOrStoreShip(); } });
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::ShipEngineering)
	{
		const FLinearColor StateCol = !EngineeringState.bOnline ? ColOffline
			: (EngineeringState.Health01 < 0.4f ? ColFault : (EngineeringState.bOverclocked ? ColCaution : SpaceUi::Green));
		DrawScreenHeader(Paint, W, EngineeringState.BayTitle,
			!EngineeringState.bOnline ? TEXT("OFFLINE")
				: (EngineeringState.Health01 < 0.4f ? TEXT("FAULT")
				: (EngineeringState.bOverclocked ? TEXT("OVERCLOCK") : TEXT("NOMINAL"))),
			StateCol, EngineeringState.GlyphName);

		if (Paint && Paint->Canvas)
		{
			SpaceUi::Card(*Paint, 18.f, 76.f, W - 36.f, 152.f, StateCol);
			SpaceUi::Label(*Paint, FString::Printf(TEXT("INTEGRITY  %.0f%%"), EngineeringState.Health01 * 100.f), 34.f, 90.f, 14.f, SpaceUi::Health(EngineeringState.Health01));
			SpaceUi::Meter(*Paint, 34.f, 114.f, W - 68.f, 14.f, EngineeringState.Health01, SpaceUi::Health(EngineeringState.Health01), 16);
			SpaceUi::Label(*Paint, FString::Printf(TEXT("THERMAL LOAD  %.0f%%   DRAW %.1f MW"), EngineeringState.Temp01 * 100.f, EngineeringState.PowerDrawMw),
				34.f, 146.f, 14.f, ColCaution);
			SpaceUi::Meter(*Paint, 34.f, 170.f, W - 68.f, 14.f, EngineeringState.Temp01, EngineeringState.Temp01 > 0.75f ? ColFault : ColCaution, 16);
		}

		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("eng_breaker"),
			EngineeringState.bOnline ? TEXT("CUT BREAKER") : TEXT("RESTORE POWER"),
			18.f, 248.f, W - 36.f, 68.f, EngineeringState.bOnline ? ColNominal : ColFault, true, EngineeringState.bOnline,
			HoveredId == TEXT("eng_breaker"),
			[this]() { if (EngineeringCommands.SetOnline) { EngineeringCommands.SetOnline(!EngineeringState.bOnline); } });

		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("eng_overclock"),
			EngineeringState.bOverclocked ? TEXT("DISABLE OVERCLOCK") : TEXT("ENGAGE OVERCLOCK"),
			18.f, 330.f, W - 36.f, 68.f, ColCaution, EngineeringState.bOnline, EngineeringState.bOverclocked,
			HoveredId == TEXT("eng_overclock"),
			[this]() { if (EngineeringCommands.SetOverclocked) { EngineeringCommands.SetOverclocked(!EngineeringState.bOverclocked); } });

		RegisterAndDrawButton(Paint, OutButtons, W, H, TEXT("eng_repair"), TEXT("DIAGNOSTIC REPAIR"),
			18.f, 412.f, W - 36.f, 72.f, SpaceUi::Green, true, false, HoveredId == TEXT("eng_repair"),
			[this]() { if (EngineeringCommands.RunRepair) { EngineeringCommands.RunRepair(); } });
		return;
	}

	if (Kind == ESpaceDiegeticScreenKind::TradeCivicKiosk && BoundMenu)
	{
		if (Paint && Paint->Canvas)
		{
			BoundMenu->Draw(*Paint, W, H);
		}
		return;
	}
}
