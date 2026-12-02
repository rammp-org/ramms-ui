// RammsZoomControl.h
//
// The zoom button: a round button at the bottom right of the 3D scene that opens a zoom slider
// above it, for an operator who cannot pinch. The slider zooms the camera as it moves (top is in,
// bottom out), with a + and a - button at its ends for a step at a time and Reset under them for
// the camera's starting zoom.
//
// The slider is as long as the screen leaves room for under the top bar (measured: the bottom of the
// bar the settings gear is in) and no longer; with no room for a usable one, the card has only its
// + and - buttons and Reset. On a short screen (landscape at a large interface size) the card goes
// beside the button instead of over it.
//
// While the engine panel (RAMMS_Panel, URammsInteractionPanelBase) is on screen where the button
// would be, the button rises above the panel, following it as it slides in and out (no higher than
// under the top bar, so a panel taller than that is covered at its title, not its buttons). Where
// that leaves room above for the button and not for the card (landscape at a large interface size),
// the open card reaches down beside the button, over the panel, until it is closed.
//
// While the slider is open, a press anywhere but on its card or the button closes it (and goes on
// to whatever it landed on, so a drag on the scene still orbits and a HUD button still works).
//
// It drives the view target through URammsCameraZoomLibrary (IRammsCameraZoom), shows only while
// there is a camera to zoom, and follows the camera's zoom while the slider is not being dragged,
// so a pinch or a double-tap drag moves it too.
//
// URammsSettingsSubsystem puts it on the viewport, above the HUD and below the settings panel,
// while the operator's "Zoom button" setting is on. Built in code, like the settings panel.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsZoomControl.generated.h"

class UButton;
class USlider;
class UWidget;

UCLASS(NotBlueprintable)
class RAMMSUI_API URammsZoomControl : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Open or close the slider. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zoom")
	void SetSliderOpen(bool bOpen);

	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	bool IsSliderOpen() const { return bSliderOpen; }

	/** Whether the button shows: there is a camera to zoom. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	bool IsButtonShown() const { return bButtonShown; }

	/** The slider's value (0 out .. 1 in). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	float GetSliderValue() const;

	/** For tests: move the slider as a drag would, zooming the camera. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zoom")
	void SimulateSliderValue(float Value);

	/** For tests: the button's distance from the bottom of the screen now (Slate units); more while it is above the engine panel. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	float GetBottomOffset() const { return BottomOffset; }

	/** For tests: the slider's length now; 0 when there is no room for it and the card has only + / - and Reset. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	float GetSliderLength() const { return ShownSliderLength; }

	/** For tests: how far below the button's bottom the card reaches (over the panel, when there is no room above). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	float GetCardDrop() const { return CardDrop; }

	/** For tests: how far down the screen the card may reach up to (under the top bar). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom")
	float GetTopLimit() const { return TopLimit; }

	/** How far the + and - buttons zoom, of the whole range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zoom", meta = (ClampMin = "0.01", ClampMax = "0.5"))
	float ZoomStep = 0.1f;

protected:
	virtual void   NativeOnInitialized() override;
	virtual void   NativeConstruct() override;
	virtual void   NativeDestruct() override;
	virtual void   NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	// Presses on the card around the controls stop here: unhandled, they would reach the game
	// viewport under this widget and orbit the camera.
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	friend class FRammsZoomOutsidePressWatcher;

	/** A press somewhere on screen (desktop pixels): closes the slider when it is off the card and the button. */
	void HandlePressAnywhere(const FVector2D& ScreenPosition);

	UFUNCTION()
	void HandleButtonClicked();

	UFUNCTION()
	void HandleZoomInClicked();

	UFUNCTION()
	void HandleZoomOutClicked();

	UFUNCTION()
	void HandleResetClicked();

	UFUNCTION()
	void HandleSliderChanged(float Value);

	UFUNCTION()
	void HandleSliderCaptureBegin();

	UFUNCTION()
	void HandleSliderCaptureEnd();

	UButton* MakeRoundButton(FName Name, float Size, UWidget* Content);
	UWidget* MakeMagnifier();
	UWidget* MakeGlyph(bool bPlus, float Size);
	void	 Nudge(float Delta);
	void	 SyncFromCamera();
	void	 UpdateButtonLook();
	/** Fit the card and slider to a root this tall (Slate units): over the button, or beside it. */
	void	 Relayout(float Height);
	/** Look for the engine panels to keep clear of and the top bar to stay under (they can come and go). */
	void	 FindNeighbours();
	/** How high the button goes now: above the engine panel while that is where the button would be. */
	void	 PlaceClearOfPanels(const FGeometry& MyGeometry);
	/** How far down the card may reach up to: under the top bar. */
	float	 MeasureTopLimit(const FGeometry& MyGeometry) const;
	/** Put Child in the column or the row as the last item, aligned to the bottom right. */
	void	 PlaceIn(class UPanelWidget* Parent, UWidget* Child, const FMargin& ChildPadding);

	/** The card over the button (tall screens) and the card beside it (short ones): one is used. */
	UPROPERTY(Transient)
	TObjectPtr<class UVerticalBox> Column;

	UPROPERTY(Transient)
	TObjectPtr<class UHorizontalBox> Row;

	UPROPERTY(Transient)
	TObjectPtr<class USizeBox> SliderBox;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> SliderCard;

	UPROPERTY(Transient)
	TObjectPtr<UButton> Button;

	UPROPERTY(Transient)
	TObjectPtr<USlider> Slider;

	/** The engine panels (RAMMS_Panel) to keep clear of, and the top bar's settings gear. */
	TArray<TWeakObjectPtr<class URammsInteractionPanelBase>> Panels;
	TWeakObjectPtr<UWidget>									TopBar;
	float													FindAgainIn = 0.0f;

	/** The button's distance from the bottom, the top limit and the slider's length now. */
	float BottomOffset = 0.0f;
	float TopLimit = 0.0f;
	float ShownSliderLength = 0.0f;

	/** The root height (and bottom offset and top limit) last laid out for, and whether the card is beside the button. */
	float LaidOutHeight = 0.0f;
	float LaidOutBottom = -1.0f;
	/** How far below the button's bottom the card reaches, beside it, when there is no room above. */
	float CardDrop = 0.0f;
	float LaidOutTop = -1.0f;
	bool  bSide = false;

	/** Sees every press in Slate, before any widget, and consumes none. */
	TSharedPtr<class FRammsZoomOutsidePressWatcher> PressWatcher;

	bool bSliderOpen = false;
	bool bButtonShown = false;
	bool bDragging = false;
	/** Set while the slider is moved from here, so its change does not zoom the camera back. */
	bool bSyncing = false;
};
