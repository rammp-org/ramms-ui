// RammsWorldTapLayer.h
//
// Makes the 3D scene tappable from under a full-screen HUD.
//
// THE PROBLEM. W_RAMMS_UI's root is a full-screen Button (tap the background to go back), and a
// UButton handles OnMouseButtonDown. Slate therefore consumes every press before it reaches the
// game viewport, so APlayerController never sees the mouse button and UPrimitiveComponent's
// OnClicked / OnInputTouchBegin can never fire for ANY actor while the HUD is up. That is in the
// widget asset, not an editor artifact: it is just as true on the robot. The markers' collision,
// trace channel and tap payload were all correct the whole time; nothing was ever pressing them.
//
// THE FIX. This widget sits inside the HUD, directly above that background button and below
// everything else in it. A press reaches it first, it traces the view, and:
//
//   - it hit something implementing IRammsWorldTappable  -> call the interface, return Handled.
//   - it hit nothing tappable                            -> hand the press to the game viewport.
//
// Handing it on is what lets the 3D scene be dragged (the orbit camera) from under the HUD. An
// unhandled press would bubble up to the background button, and Slate bubbles through every
// ancestor whatever its own hit-test visibility, so the button would take it and capture the
// pointer: the viewport would never see the touch begin or the drag that follows. So the layer
// passes the press to the viewport's own handler and returns its reply (and the capture it asks
// for), exactly as if no HUD were there; the moves and the release then reach the viewport too.
//
// The background button still gets its tap. A watcher on Slate's input sees the release of a
// press the layer handed on, and when it was a tap -- it moved less than BackgroundTapSlop and
// lasted less than BackgroundTapSeconds -- the layer fires that button's OnClicked, so tapping
// empty space still closes the engine panel and the portal. A drag only orbits. Every UMG control
// above this layer still takes its own presses first.
//
// DOUBLE-TAP AND DRAG ZOOMS, for anyone who cannot pinch. A tap on the scene, then a press near
// it within DoubleTapSeconds, starts a zoom instead of an orbit: that second press is not handed
// to the scene, and the layer keeps the pointer; sliding down zooms in and up zooms out, as in map
// apps, ZoomDragSpan for the camera's whole range. It zooms the view target (IRammsCameraZoom, through
// URammsCameraZoomLibrary) and is on while the operator's setting (URammsUserSettings::
// bDoubleTapDragZoom) and bDoubleTapDragZoom are, and there is a camera to zoom. While it is, a tap's
// background click waits DoubleTapSeconds, and is dropped when the tap turns out to be the first of
// a double-tap: closing the portal under a zoom would be a surprise.
//
// Z-ORDER IS THE WHOLE INSTALLATION. "Above the background button, below the rest of the UI" is
// only expressible INSIDE the HUD's own tree -- a widget added to the player screen is either in
// front of the UI (and steals its presses) or behind the button (and never sees one). Put this as
// the FIRST child of the overlay that holds the HUD.
//
// It deliberately does not go through APlayerController. Besides the button above, this project
// has repeatedly found mouse buttons not reaching PlayerInput at all (PIE in the level viewport,
// pixel streaming) while Slate had the pointer throughout. Slate is the layer that reliably has
// the press, so the hit test is done from here.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "RammsWorldTapLayer.generated.h"

UCLASS(meta = (DisplayName = "Ramms World Tap Layer"))
class RAMMSUI_API URammsWorldTapLayer : public UUserWidget
{
	GENERATED_BODY()

public:
	URammsWorldTapLayer(const FObjectInitializer& ObjectInitializer);

	/** Off makes this layer pass every press straight through, as if it were not here. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction")
	bool bTapsEnabled = true;

	/**
	 * The channel the view is traced on. Visibility, to match what a collider blocks to be
	 * clickable at all and what APlayerController's own click trace uses, so a thing set up for
	 * one route is reachable by the other.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction")
	TEnumAsByte<ECollisionChannel> TapChannel = ECC_Visibility;

	/**
	 * Hand a press that reaches nothing tappable to the game viewport, so the scene behind the HUD
	 * can be dragged (the orbit camera). Off: such a press bubbles up to the HUD's background
	 * button, as before, and nothing behind the HUD can be dragged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction")
	bool bPassPressesToScene = true;

	/** A press handed to the scene that moves less than this (Slate units) and ... */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction", meta = (ClampMin = "0"))
	float BackgroundTapSlop = 24.0f;

	/** ... ends within this many seconds is a tap, and clicks the HUD's background button. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction", meta = (ClampMin = "0"))
	float BackgroundTapSeconds = 0.5f;

	/** Double-tap and drag on the scene zooms the camera (with the operator's setting on too). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction|Zoom")
	bool bDoubleTapDragZoom = true;

	/** The most seconds from a tap's release to the press that makes it a double-tap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction|Zoom", meta = (ClampMin = "0.05", ClampMax = "1"))
	float DoubleTapSeconds = 0.35f;

	/** The farthest (Slate units) that second press may be from the tap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction|Zoom", meta = (ClampMin = "0"))
	float DoubleTapSlop = 80.0f;

	/** How far (Slate units) a double-tap drag moves to go through the camera's whole zoom range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction|Zoom", meta = (ClampMin = "50"))
	float ZoomDragSpan = 600.0f;

	/** Whether a double-tap drag is zooming now. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Interaction|Zoom")
	bool IsDragZooming() const { return ZoomPointer != INDEX_NONE; }

	/** How far into the scene a tap reaches, in Unreal units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction")
	float TapTraceDistance = 100000.0f;

	/**
	 * Refuse a tap on a tappable that solid geometry hides.
	 *
	 * OFF, because in this project "blocks the Visibility channel" is not a usable stand-in for
	 * "the operator can see it". BP_CameraProjectionActor's procedural mesh has its rendering
	 * visibility toggled off while its collision stays, so it is an invisible wall across the view
	 * that would hide most markers behind it -- measured: with occlusion respected, three of four
	 * staged markers became untappable and nothing on screen said why.
	 *
	 * The honest version of this test needs a notion of visible occluders that the engine's
	 * collision channels do not give us here. Until there is one, a tap reaches the nearest
	 * tappable on the ray whatever is in front of it. Turn this on in a project where the
	 * Visibility channel does mean visibility.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Interaction")
	bool bRejectOccludedTaps = false;

	/**
	 * Trace the view at a VIEWPORT PIXEL position and tap the nearest tappable on that ray.
	 *
	 * Public and callable so a tap can be driven without a pointer at all -- a test, a remote
	 * command, an on-screen control that names a target. Returns whether anything took it.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Interaction")
	bool TapAtScreenPosition(FVector2D ScreenPosition);

	/** The thing a tap at this pixel would reach, without tapping it. Null when that is nothing. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Interaction")
	UObject* FindTappableAtScreenPosition(FVector2D ScreenPosition, FHitResult& OutHit);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void				NativePreConstruct() override;
	virtual void				NativeConstruct() override;
	virtual void				NativeDestruct() override;
	virtual FReply				NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply				NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply				NativeOnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply				NativeOnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;
	virtual FReply				NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply				NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply				NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void				NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

	/** Absolute Slate coordinates -> viewport pixels, which is what deprojection wants. */
	bool ScreenPositionFromPointer(const FPointerEvent& PointerEvent, FVector2D& OutViewportPixels) const;

	/** The interface implementer a hit stands for: the component if it implements it, else the actor. */
	static UObject* ResolveTappable(const FHitResult& Hit);

private:
	friend class FRammsBackgroundTapWatcher;

	/** Give a press to the game viewport's own handler and return its reply; Unhandled if there is none. */
	FReply PassToScene(const FPointerEvent& PointerEvent, bool bTouch);

	// The watcher's calls: a move or release of a pointer, any widget's.
	void TrackBackgroundPress(const FPointerEvent& PointerEvent);
	void EndBackgroundPress(const FPointerEvent& PointerEvent);

	/** Click the HUD's background button, as a tap on the scene does. */
	void ClickBackground();

	/** Whether double-tap-and-drag zoom is on and has a camera to zoom. */
	bool IsZoomGestureOn() const;

	/** Start a zoom if this press is the second of a double-tap on the scene. */
	bool TryBeginDragZoom(const FPointerEvent& PointerEvent, bool bTouch);
	void UpdateDragZoom(const FPointerEvent& PointerEvent);
	void EndDragZoom();
	bool IsZoomPointer(const FPointerEvent& PointerEvent) const;

	/** Slate units per desktop pixel's inverse: the layer's geometry scale, 1 before it has one. */
	float PointerScale() const;

	/** The button this layer sits in (W_RAMMS_UI's BTN_Back), whose click a background tap fires. */
	TWeakObjectPtr<class UButton> BackgroundButton;

	TSharedPtr<class FRammsBackgroundTapWatcher> TapWatcher;

	/** The press handed to the scene that could still be a tap: its pointer, start, time and travel. */
	int32	  PendingPointer = INDEX_NONE;
	bool	  bPendingTouch = false;
	FVector2D PendingStart = FVector2D::ZeroVector;
	double	  PendingTime = 0.0;
	float	  PendingTravel = 0.0f;

	/** The last tap on the scene: when it was released (negative: none to pair with), where, and how. */
	double	  LastSceneTapTime = -1.0;
	FVector2D LastSceneTapPosition = FVector2D::ZeroVector;
	bool	  bLastSceneTapTouch = false;

	/** A tap's background click, waiting to see whether the tap is the first of a double-tap. */
	FTimerHandle DelayedBackgroundClick;

	/** The pointer of the double-tap drag zooming now (INDEX_NONE: none), where it started and from what zoom. */
	int32 ZoomPointer = INDEX_NONE;
	bool  bZoomTouch = false;
	float ZoomStartY = 0.0f;
	float ZoomStartValue = 0.0f;
};
