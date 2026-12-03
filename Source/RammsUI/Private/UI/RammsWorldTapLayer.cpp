#include "UI/RammsWorldTapLayer.h"

#include "Blueprint/SlateBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Engine/Engine.h"
#include "RammsBridgeSubsystem.h"
#include "RammsCameraZoom.h"
#include "RammsUserSettings.h"
#include "TimerManager.h"
#include "RammsWorldTappable.h"
#include "Slate/SObjectWidget.h"
#include "UI/RammsBoundingBoxOverlay.h"
#include "UI/RammsCameraWidget.h"
#include "UI/RammsDetectionPOILayer.h"
#include "UI/RammsDetectionWorldLabels.h"
#include "RammsDetectionWorldMarkers.h"
#include "UObject/UObjectIterator.h"
#include "UI/RammsSceneCameraView.h"
#include "Widgets/SViewport.h"

/**
 * Sees every pointer move and release in Slate, before any widget does, and consumes none: so the
 * layer learns how a press it handed to the scene ended even though the viewport captured it.
 */
class FRammsBackgroundTapWatcher : public IInputProcessor
{
public:
	explicit FRammsBackgroundTapWatcher(URammsWorldTapLayer* InLayer)
		: Layer(InLayer)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		if (URammsWorldTapLayer* L = Layer.Get())
		{
			L->TrackBackgroundPress(MouseEvent);
			L->TrackSurfacePress(MouseEvent);
		}
		return false;
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		if (URammsWorldTapLayer* L = Layer.Get())
		{
			L->BeginSurfacePress(MouseEvent);
		}
		return false;
	}

	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		if (URammsWorldTapLayer* L = Layer.Get())
		{
			L->EndBackgroundPress(MouseEvent);
			L->EndSurfacePress(MouseEvent);
		}
		return false;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("RammsBackgroundTapWatcher"); }

private:
	TWeakObjectPtr<URammsWorldTapLayer> Layer;
};

URammsWorldTapLayer::URammsWorldTapLayer(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Visible, not the UUserWidget default of SelfHitTestInvisible: this layer's whole job is to
	// be the thing a press lands on. It has no children of its own to hit-test instead.
	SetVisibility(ESlateVisibility::Visible);
}

void URammsWorldTapLayer::NativePreConstruct()
{
	Super::NativePreConstruct();

	// An archetype placed in a widget tree carries its own serialized Visibility, and a layer that
	// came through as SelfHitTestInvisible is silently inert -- it paints nothing, so there is
	// nothing to notice. Collapsed and Hidden are left alone: those are someone turning it off.
	const ESlateVisibility Current = GetVisibility();
	if (Current == ESlateVisibility::SelfHitTestInvisible || Current == ESlateVisibility::HitTestInvisible)
	{
		SetVisibility(ESlateVisibility::Visible);
	}
}

void URammsWorldTapLayer::NativeConstruct()
{
	Super::NativeConstruct();

	// The background button is the nearest button this layer sits inside (W_RAMMS_UI's BTN_Back).
	BackgroundButton.Reset();
	for (UPanelWidget* Parent = GetParent(); Parent; Parent = Parent->GetParent())
	{
		if (UButton* Button = Cast<UButton>(Parent))
		{
			BackgroundButton = Button;
			break;
		}
	}

	if (!TapWatcher.IsValid() && FSlateApplication::IsInitialized() && !IsDesignTime())
	{
		TapWatcher = MakeShared<FRammsBackgroundTapWatcher>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(TapWatcher);
	}
}

void URammsWorldTapLayer::NativeDestruct()
{
	if (TapWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(TapWatcher);
	}
	TapWatcher.Reset();
	PendingPointer = INDEX_NONE;
	SurfacePointer = INDEX_NONE;
	ZoomPointer = INDEX_NONE;
	LastSceneTapTime = -1.0;
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DelayedBackgroundClick);
	}
	Super::NativeDestruct();
}

FReply URammsWorldTapLayer::PassToScene(const FPointerEvent& PointerEvent, bool bTouch)
{
	const UWorld*		 World = GetWorld();
	UGameViewportClient* GameViewport = World ? World->GetGameViewport() : nullptr;
	TSharedPtr<SViewport> Viewport = GameViewport ? GameViewport->GetGameViewportWidget() : nullptr;
	if (!bPassPressesToScene || !Viewport.IsValid())
	{
		return FReply::Unhandled();
	}

	// The viewport's own geometry, since it turns the press into viewport pixels from it. Its reply
	// may capture the pointer to the viewport, which Slate can honour: the viewport is on this
	// press's widget path, as the root of the HUD's whole tree.
	const FGeometry& ViewportGeometry = Viewport->GetTickSpaceGeometry();
	FReply			 Reply = bTouch ? Viewport->OnTouchStarted(ViewportGeometry, PointerEvent) : Viewport->OnMouseButtonDown(ViewportGeometry, PointerEvent);
	if (!Reply.IsEventHandled())
	{
		// Nothing in the game wanted it: let it bubble up to the background button as before.
		return FReply::Unhandled();
	}

	// It might be a tap on the background, which the background button should still get, or the
	// first tap of a double-tap.
	if (bTouch || PointerEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		PendingPointer = static_cast<int32>(PointerEvent.GetPointerIndex());
		bPendingTouch = bTouch;
		PendingStart = PointerEvent.GetScreenSpacePosition();
		PendingTime = FPlatformTime::Seconds();
		PendingTravel = 0.0f;
	}
	return Reply;
}

void URammsWorldTapLayer::TrackBackgroundPress(const FPointerEvent& PointerEvent)
{
	if (PendingPointer != INDEX_NONE && static_cast<int32>(PointerEvent.GetPointerIndex()) == PendingPointer && PointerEvent.IsTouchEvent() == bPendingTouch)
	{
		PendingTravel = FMath::Max(PendingTravel, static_cast<float>(FVector2D::Distance(PointerEvent.GetScreenSpacePosition(), PendingStart)));
	}
}

void URammsWorldTapLayer::EndBackgroundPress(const FPointerEvent& PointerEvent)
{
	if (PendingPointer == INDEX_NONE || static_cast<int32>(PointerEvent.GetPointerIndex()) != PendingPointer || PointerEvent.IsTouchEvent() != bPendingTouch)
	{
		return;
	}
	TrackBackgroundPress(PointerEvent); // the release's own position counts: before the pointer is cleared
	PendingPointer = INDEX_NONE;

	// The slop is in Slate units; the event's positions are desktop pixels.
	const bool bTap = PendingTravel <= BackgroundTapSlop * PointerScale() && FPlatformTime::Seconds() - PendingTime <= BackgroundTapSeconds;
	if (!bTap)
	{
		return;
	}
	if (!IsZoomGestureOn())
	{
		ClickBackground(true);
		return;
	}
	// It may be the first tap of a double-tap: remember it, and click only once no second press came.
	LastSceneTapTime = FPlatformTime::Seconds();
	LastSceneTapPosition = PointerEvent.GetScreenSpacePosition();
	bLastSceneTapTouch = bPendingTouch;
	// What the bridge had posted by this tap: a tap on an object or a button in the wait comes after
	// it, and its deselect then would undo that object's tap. The background click still happens.
	const URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr;
	const int32					 PostedBefore = Bridge ? Bridge->GetLatestSequence() : 0;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(DelayedBackgroundClick, FTimerDelegate::CreateWeakLambda(this, [this, PostedBefore]() {
			const URammsBridgeSubsystem* Now = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr;
			ClickBackground(!Now || Now->GetLatestSequence() == PostedBefore);
		}),
			DoubleTapSeconds, false);
	}
	else
	{
		ClickBackground(true);
	}
}

void URammsWorldTapLayer::ClickBackground(bool bTapOff)
{
	if (BackgroundButton.IsValid() && BackgroundButton->GetIsEnabled())
	{
		BackgroundButton->OnClicked.Broadcast();
	}
	if (bTapOff)
	{
		PostTapOff(); // a tap on the scene that reached nothing tappable
	}
}

bool URammsWorldTapLayer::IsTapPointer(const FPointerEvent& PointerEvent)
{
	return PointerEvent.IsTouchEvent() || PointerEvent.GetEffectingButton() == EKeys::LeftMouseButton;
}

void URammsWorldTapLayer::ArmSurfacePress(const FPointerEvent& PointerEvent)
{
	SurfacePointer = static_cast<int32>(PointerEvent.GetPointerIndex());
	bSurfaceTouch = PointerEvent.IsTouchEvent();
	SurfaceStart = PointerEvent.GetScreenSpacePosition();
	SurfaceTime = FPlatformTime::Seconds();
	SurfaceTravel = 0.0f;
}

void URammsWorldTapLayer::BeginSurfacePress(const FPointerEvent& PointerEvent)
{
	if (!IsTapPointer(PointerEvent))
	{
		return; // a right or middle click is not a tap
	}
	if (IsTapOffSurfaceAt(PointerEvent.GetScreenSpacePosition()))
	{
		ArmSurfacePress(PointerEvent);
	}
	else if (static_cast<int32>(PointerEvent.GetPointerIndex()) == SurfacePointer && PointerEvent.IsTouchEvent() == bSurfaceTouch)
	{
		SurfacePointer = INDEX_NONE; // that pointer is pressing something else now
	}
}

void URammsWorldTapLayer::TrackSurfacePress(const FPointerEvent& PointerEvent)
{
	if (static_cast<int32>(PointerEvent.GetPointerIndex()) == SurfacePointer && PointerEvent.IsTouchEvent() == bSurfaceTouch)
	{
		SurfaceTravel = FMath::Max(SurfaceTravel, static_cast<float>(FVector2D::Distance(SurfaceStart, PointerEvent.GetScreenSpacePosition())));
	}
}

void URammsWorldTapLayer::EndSurfacePress(const FPointerEvent& PointerEvent)
{
	if (!IsTapPointer(PointerEvent) || static_cast<int32>(PointerEvent.GetPointerIndex()) != SurfacePointer
		|| PointerEvent.IsTouchEvent() != bSurfaceTouch)
	{
		return;
	}
	TrackSurfacePress(PointerEvent); // the release's own position counts: before the pointer is cleared
	SurfacePointer = INDEX_NONE;
	// The same test as a tap on the scene: a drag or a long press is not a tap.
	if (SurfaceTravel <= BackgroundTapSlop * PointerScale() && FPlatformTime::Seconds() - SurfaceTime <= BackgroundTapSeconds)
	{
		PostTapOff();
	}
}

bool URammsWorldTapLayer::IsTapOffSurfaceAt(FVector2D ScreenPosition) const
{
	if (!FSlateApplication::IsInitialized() || !bTapsEnabled)
	{
		return false;
	}
	// This layer's HUD: the user widget whose tree holds the background button (W_RAMMS_UI), or this
	// layer. Only a press in it is this layer's to judge, so two HUDs do not both deselect for one tap.
	const UUserWidget* Hud = BackgroundButton.IsValid() ? BackgroundButton->GetTypedOuter<UUserWidget>() : GetTypedOuter<UUserWidget>();
	FSlateApplication& Slate = FSlateApplication::Get();
	const FWidgetPath  Path = Slate.LocateWindowUnderMouse(ScreenPosition, Slate.GetInteractiveTopLevelWindows(), false, 0);
	static const FName ObjectWidgetType(TEXT("SObjectWidget"));
	const auto		   UserWidgetOf = [](const TSharedRef<SWidget>& Widget) -> const UUserWidget* {
		  return Widget->GetType() == ObjectWidgetType ? StaticCastSharedRef<SObjectWidget>(Widget)->GetWidgetObject() : nullptr;
	};
	bool bInHud = false;
	for (const FArrangedWidget& Arranged : Path.Widgets.GetInternalArray())
	{
		bInHud |= UserWidgetOf(Arranged.Widget) == Hud;
	}
	if (!bInHud)
	{
		return false;
	}
	// From the widget under the finger up to the first user widget: a control on the way took the
	// press (a camera widget's own buttons); otherwise that user widget says what was pressed.
	static const TSet<FName> Controls = { TEXT("SButton"), TEXT("SCheckBox"), TEXT("SSlider"), TEXT("SEditableText"),
		TEXT("SEditableTextBox"), TEXT("SMultiLineEditableText"), TEXT("SComboButton"), TEXT("SScrollBar"), TEXT("SScrollBox") };
	for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
	{
		const TSharedRef<SWidget>& Widget = Path.Widgets[Index].Widget;
		if (Controls.Contains(Widget->GetType()) || Widget->GetTypeAsString().StartsWith(TEXT("SSpinBox")))
		{
			return false;
		}
		if (const UUserWidget* Pressed = UserWidgetOf(Widget))
		{
			// A camera that reports taps on its image itself (with the point on the frame) sends its
			// own object_tapped for this press: a tap-off here would send a second one.
			if (const URammsCameraWidget* Camera = Cast<URammsCameraWidget>(Pressed); Camera && Camera->IsImageTapAt(ScreenPosition))
			{
				return false;
			}
			// A camera image (the scene camera, the portal's overlay camera) or the gaps on one. Not
			// this layer: a press on it is a press on the scene, which ClickBackground answers once it
			// knows it was a tap. Nor the HUD's own widgets, the engine panel or the top bar.
			return Pressed->IsA<URammsCameraWidget>() || Pressed->IsA<URammsSceneCameraView>()
				|| Pressed->IsA<URammsDetectionPOILayer>() || Pressed->IsA<URammsBoundingBoxOverlay>();
		}
	}
	return false;
}

void URammsWorldTapLayer::PostTapOff()
{
	if (!bTapsEnabled || !bTapOffToDeselect || !URammsUserSettings::Get()->bTapOffToDeselect)
	{
		return;
	}
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->PostObjectTapped(FString()); // no instance_id: deselect
		++TapOffsPosted;
	}
}

float URammsWorldTapLayer::PointerScale() const
{
	const float Scale = GetCachedGeometry().Scale;
	return Scale > 0.0f ? Scale : 1.0f;
}

bool URammsWorldTapLayer::IsZoomGestureOn() const
{
	return bDoubleTapDragZoom && URammsUserSettings::Get()->bDoubleTapDragZoom && URammsCameraZoomLibrary::CanZoom(this);
}

bool URammsWorldTapLayer::TryBeginDragZoom(const FPointerEvent& PointerEvent, bool bTouch)
{
	if (LastSceneTapTime < 0.0 || ZoomPointer != INDEX_NONE)
	{
		return false;
	}
	const bool bInTime = FPlatformTime::Seconds() - LastSceneTapTime <= DoubleTapSeconds;
	const bool bNear = FVector2D::Distance(PointerEvent.GetScreenSpacePosition(), LastSceneTapPosition) <= DoubleTapSlop * PointerScale();
	if (!bInTime || !bNear || bTouch != bLastSceneTapTouch || !IsZoomGestureOn())
	{
		return false;
	}
	float StartZoom = 0.0f;
	if (!URammsCameraZoomLibrary::GetZoom(this, StartZoom))
	{
		return false;
	}
	// The tap was the first of a double-tap, not a tap on the background.
	LastSceneTapTime = -1.0;
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DelayedBackgroundClick);
	}
	ZoomPointer = static_cast<int32>(PointerEvent.GetPointerIndex());
	bZoomTouch = bTouch;
	ZoomStartY = static_cast<float>(PointerEvent.GetScreenSpacePosition().Y);
	ZoomStartValue = StartZoom;
	return true;
}

bool URammsWorldTapLayer::IsZoomPointer(const FPointerEvent& PointerEvent) const
{
	return ZoomPointer != INDEX_NONE && static_cast<int32>(PointerEvent.GetPointerIndex()) == ZoomPointer && PointerEvent.IsTouchEvent() == bZoomTouch;
}

void URammsWorldTapLayer::UpdateDragZoom(const FPointerEvent& PointerEvent)
{
	// Down zooms in, up zooms out, as in map apps.
	const float Travel = (static_cast<float>(PointerEvent.GetScreenSpacePosition().Y) - ZoomStartY) / PointerScale();
	URammsCameraZoomLibrary::SetZoom(this, FMath::Clamp(ZoomStartValue + Travel / FMath::Max(ZoomDragSpan, 1.0f), 0.0f, 1.0f));
}

void URammsWorldTapLayer::EndDragZoom()
{
	ZoomPointer = INDEX_NONE;
}

TSharedRef<SWidget> URammsWorldTapLayer::RebuildWidget()
{
	// A root of its own, so the layer has real geometry to be hit-tested over. SelfHitTestInvisible
	// on the canvas and Visible on the layer: this widget answers for its whole rect, and anything
	// a designer later puts inside it keeps its own hit testing.
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("TapCanvas"));
		if (Root)
		{
			Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
			WidgetTree->RootWidget = Root;
		}
	}
	return Super::RebuildWidget();
}

bool URammsWorldTapLayer::ScreenPositionFromPointer(const FPointerEvent& PointerEvent, FVector2D& OutViewportPixels) const
{
	// AbsoluteToViewport silently writes (0,0) when there is no game viewport to convert against,
	// and (0,0) is a perfectly valid pixel: a press anywhere would then trace through the top-left
	// corner and could report a tap on whatever happens to be there. Check its own precondition
	// first and say no instead.
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || !World->GetGameViewport())
	{
		return false;
	}

	// Slate hands out absolute desktop coordinates; deprojection wants viewport pixels. The two
	// differ by the viewport's position on the desktop AND by DPI scale, so this conversion is not
	// optional -- skipping it puts the ray through a different part of the scene on every monitor.
	FVector2D PixelPosition = FVector2D::ZeroVector;
	FVector2D ViewportPosition = FVector2D::ZeroVector;
	USlateBlueprintLibrary::AbsoluteToViewport(this, PointerEvent.GetScreenSpacePosition(), PixelPosition, ViewportPosition);
	OutViewportPixels = PixelPosition;
	return true;
}

UObject* URammsWorldTapLayer::ResolveTappable(const FHitResult& Hit)
{
	// The component first: one actor may carry several separately tappable parts, and the part that
	// was actually hit is the more specific answer whenever it has one.
	if (UPrimitiveComponent* Component = Hit.GetComponent())
	{
		if (Component->Implements<URammsWorldTappable>())
		{
			return Component;
		}
	}
	if (AActor* Actor = Hit.GetActor())
	{
		if (Actor->Implements<URammsWorldTappable>())
		{
			return Actor;
		}
	}
	return nullptr;
}

UObject* URammsWorldTapLayer::FindTappableAtScreenPosition(FVector2D ScreenPosition, FHitResult& OutHit)
{
	OutHit = FHitResult();

	APlayerController* Controller = GetOwningPlayer();
	UWorld*			   World = GetWorld();
	if (!Controller || !World)
	{
		return nullptr;
	}

	FVector Origin = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	if (!Controller->DeprojectScreenPositionToWorld(ScreenPosition.X, ScreenPosition.Y, Origin, Direction))
	{
		return nullptr;
	}

	const FVector End = Origin + Direction * TapTraceDistance;

	FCollisionQueryParams Params(FName(TEXT("RammsWorldTap")), /*bTraceComplex=*/false);
	if (const APawn* Pawn = Controller->GetPawn())
	{
		Params.AddIgnoredActor(Pawn);
	}

	// bIgnoreBlocks: collect TOUCHES along the whole ray and never stop at a blocker.
	//
	// This is the difference between the feature working and not. A detection marker overlaps the
	// tap channel rather than blocking it (ARammsDetectionWorldMarker::TapChannel says why it must
	// not block), so it is a touch -- and an ordinary multi-trace ends at the first blocking hit,
	// which discards every touch beyond it. The markers sit AT the objects they stand for, behind
	// those objects' meshes and, in this project, behind the camera projection actor's hidden
	// procedural mesh. Measured without this flag: one marker of four was reachable.
	//
	// Ignoring blocks is also why nothing here has to "look past" an occluder a few at a time: a
	// rule that drops blockers to keep searching has to decide how many to drop, and any answer to
	// that is arbitrary. Occlusion, if it is wanted at all, is one explicit test below.
	Params.bIgnoreBlocks = true;

	TArray<FHitResult> Hits;
	World->LineTraceMultiByChannel(Hits, Origin, End, TapChannel, Params);

	const FHitResult* Nearest = nullptr;
	UObject*		  Tappable = nullptr;
	for (const FHitResult& Hit : Hits) // sorted near to far
	{
		if (UObject* Candidate = ResolveTappable(Hit))
		{
			Nearest = &Hit;
			Tappable = Candidate;
			break;
		}
	}
	if (!Tappable)
	{
		return nullptr;
	}

	if (bRejectOccludedTaps)
	{
		FCollisionQueryParams OcclusionParams(FName(TEXT("RammsWorldTapOcclusion")), /*bTraceComplex=*/false);
		if (const APawn* Pawn = Controller->GetPawn())
		{
			OcclusionParams.AddIgnoredActor(Pawn);
		}
		FHitResult Blocker;
		if (World->LineTraceSingleByChannel(Blocker, Origin, End, TapChannel, OcclusionParams)
			&& Blocker.Distance < Nearest->Distance)
		{
			return nullptr;
		}
	}

	OutHit = *Nearest;
	return Tappable;
}

bool URammsWorldTapLayer::TapAtScreenPosition(FVector2D ScreenPosition)
{
	if (!bTapsEnabled)
	{
		return false;
	}

	FHitResult Hit;
	UObject*   Tappable = FindTappableAtScreenPosition(ScreenPosition, Hit);
	if (!Tappable)
	{
		return false;
	}

	// The one way in. A marker's OnClicked and OnInputTouchBegin call this same event where they
	// fire at all, so a Blueprint override of it covers every route rather than just this one.
	IRammsWorldTappable::Execute_OnRammsWorldTapped(Tappable, Hit);
	return true;
}

bool URammsWorldTapLayer::TapLabelAt(FVector2D AbsolutePosition)
{
	if (!bTapsEnabled)
	{
		return false;
	}
	// A 3D box's label (URammsDetectionWorldLabels, drawn over this layer but taking no press) selects
	// its object as the box does: before the trace, which would go past the label to whatever is behind.
	const UWorld* World = GetWorld();
	for (TObjectIterator<URammsDetectionWorldLabels> It; It; ++It)
	{
		if (It->IsTemplate() || It->GetWorld() != World)
		{
			continue;
		}
		if (ARammsDetectionWorldMarker* Marker = It->FindLabelMarkerAt(AbsolutePosition))
		{
			IRammsWorldTappable::Execute_OnRammsWorldTapped(Marker, FHitResult());
			return true;
		}
	}
	return false;
}

FReply URammsWorldTapLayer::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Only the primary button taps. A right-click belongs to whatever is behind this layer.
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (TapLabelAt(InMouseEvent.GetScreenSpacePosition()))
		{
			return FReply::Handled();
		}
		FVector2D ScreenPosition = FVector2D::ZeroVector;
		if (ScreenPositionFromPointer(InMouseEvent, ScreenPosition) && TapAtScreenPosition(ScreenPosition))
		{
			return FReply::Handled();
		}
	}

	// A touch got here as the mouse fallback of a touch press nobody handled, PassToScene included
	// (bPassPressesToScene off, or no viewport): let it bubble on to the background button.
	if (!InMouseEvent.IsTouchEvent())
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && TryBeginDragZoom(InMouseEvent, false))
		{
			return FReply::Handled().CaptureMouse(TakeWidget());
		}
		const FReply Reply = PassToScene(InMouseEvent, false);
		if (Reply.IsEventHandled())
		{
			return Reply;
		}
	}
	// Nothing took it (bPassPressesToScene off, or the scene left it): it bubbles up to the background
	// button, which clicks for it, and is a tap off if it ends as a tap.
	if (bTapsEnabled && IsTapPointer(InMouseEvent))
	{
		ArmSurfacePress(InMouseEvent);
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply URammsWorldTapLayer::NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	if (TapLabelAt(InTouchEvent.GetScreenSpacePosition()))
	{
		return FReply::Handled();
	}
	FVector2D ScreenPosition = FVector2D::ZeroVector;
	if (ScreenPositionFromPointer(InTouchEvent, ScreenPosition) && TapAtScreenPosition(ScreenPosition))
	{
		return FReply::Handled();
	}
	// The second press of a double-tap zooms, and is kept from the scene so it does not orbit too.
	if (TryBeginDragZoom(InTouchEvent, true))
	{
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	const FReply Reply = PassToScene(InTouchEvent, true);
	if (Reply.IsEventHandled())
	{
		return Reply;
	}
	if (bTapsEnabled)
	{
		ArmSurfacePress(InTouchEvent); // as for the mouse above
	}
	return Super::NativeOnTouchStarted(InGeometry, InTouchEvent);
}

FReply URammsWorldTapLayer::NativeOnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	if (IsZoomPointer(InTouchEvent))
	{
		UpdateDragZoom(InTouchEvent);
		return FReply::Handled();
	}
	return Super::NativeOnTouchMoved(InGeometry, InTouchEvent);
}

FReply URammsWorldTapLayer::NativeOnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	if (IsZoomPointer(InTouchEvent))
	{
		UpdateDragZoom(InTouchEvent);
		EndDragZoom();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnTouchEnded(InGeometry, InTouchEvent);
}

FReply URammsWorldTapLayer::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsZoomPointer(InMouseEvent))
	{
		UpdateDragZoom(InMouseEvent);
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply URammsWorldTapLayer::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsZoomPointer(InMouseEvent) && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		UpdateDragZoom(InMouseEvent);
		EndDragZoom();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply URammsWorldTapLayer::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Slate turns the second click of a quick pair into this rather than a button down: a mouse's
	// double-click-and-drag zooms as a finger's double-tap does, and any other double-click is the
	// press it would have been.
	if (!InMouseEvent.IsTouchEvent() && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && TryBeginDragZoom(InMouseEvent, false))
	{
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

void URammsWorldTapLayer::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	EndDragZoom();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}
