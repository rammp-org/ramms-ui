// RammsViewControl.h
//
// The view button: a round button with an eye at the bottom left of the 3D scene, mirroring the zoom
// button (URammsZoomControl) at the bottom right. It opens a card over it with a top-down picture of
// the wheelchair and a button for each of the project's ready-made views around it (virtual
// cameras: in front of the chair, over the shoulder, overhead, the 3D orbit view, ...), placed
// where each looks from. A tap on one switches the screen to it; the one in use is highlighted and
// named at the top of the card.
//
// The card is as tall as the screen leaves room for under the top bar, and no taller; on a short
// screen (landscape at a large interface size) it goes beside the button instead of over it. While
// the engine panel (RAMMS_Panel) is where the button would be, the button rises above it, as the
// zoom button does.
//
// While the card is open, a press anywhere but on it or the button closes it (and goes on to
// whatever it landed on, so a drag on the scene still orbits).
//
// It drives the views through URammsVirtualViewsLibrary (IRammsVirtualViews) and shows only while
// there are views. URammsSettingsSubsystem puts it on the viewport, above the HUD and below the
// settings panel, while the operator's "View button" setting is on. Built in code, like the zoom
// button.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsVirtualViews.h"
#include "RammsViewControl.generated.h"

class UButton;
class UImage;
class UOverlay;
class USizeBox;
class UTextBlock;
class UWidget;

/** What one view button's click calls: UButton's OnClicked says nothing about which button it was. */
UCLASS(Transient)
class URammsViewButtonHandler : public UObject
{
	GENERATED_BODY()

public:
	FName								 Id;
	TWeakObjectPtr<class URammsViewControl> Control;

	UFUNCTION()
	void HandleClicked();
};

UCLASS(NotBlueprintable)
class RAMMSUI_API URammsViewControl : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Open or close the views card. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Views")
	void SetMenuOpen(bool bOpen);

	UFUNCTION(BlueprintPure, Category = "RAMMS|Views")
	bool IsMenuOpen() const { return bMenuOpen; }

	/** Whether the button shows: there are views to choose from. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Views")
	bool IsButtonShown() const { return bButtonShown; }

	/** The views the card offers now, in its order. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Views")
	TArray<FName> GetMenuViews() const;

	/** For tests: tap the card's button for the view Id; false when the card has none. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Views")
	bool SimulateViewTap(FName Id);

	/** For tests: the button's distance from the bottom of the screen now (Slate units); more while it is above the engine panel. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Views")
	float GetBottomOffset() const { return BottomOffset; }

	/** For tests: the picture's height on the card now (Slate units). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Views")
	float GetDiagramHeight() const { return DiagramHeight; }

protected:
	virtual void   NativeOnInitialized() override;
	virtual void   NativeConstruct() override;
	virtual void   NativeDestruct() override;
	virtual void   NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	// Presses on the card around the buttons stop here: unhandled, they would reach the game
	// viewport under this widget and orbit the camera.
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	friend class FRammsViewOutsidePressWatcher;

	/** A press somewhere on screen (desktop pixels): closes the card when it is off the card and the button. */
	void HandlePressAnywhere(const FVector2D& ScreenPosition);

	UFUNCTION()
	void HandleButtonClicked();

	UButton* MakeRoundButton(FName Name, float Size, UWidget* Content, const FLinearColor& Fill);
	UWidget* MakeEye();
	/** Ask the views for their list, picture and the one in use; rebuild the buttons when the list changed. */
	void	 RefreshViews();
	void	 RebuildViewButtons();
	/** Highlight the view in use and name it. */
	void	 ShowActive(FName Active);
	void	 UpdateButtonLook();
	/** Fit the card to a root this tall (Slate units): over the button, or beside it; and place the view buttons. */
	void	 Relayout(const FVector2D& Size);
	void	 PlaceViewButtons();
	/** Put Child in the column or the row, aligned to the bottom left. */
	void	 PlaceIn(class UPanelWidget* Parent, UWidget* Child, const FMargin& ChildPadding);
	void	 SwitchTo(FName Id);

	friend class URammsViewButtonHandler;

	/** The card over the button (tall screens) and the row with the card beside it (short ones): one is used. */
	UPROPERTY(Transient)
	TObjectPtr<class UVerticalBox> Column;

	UPROPERTY(Transient)
	TObjectPtr<class UHorizontalBox> Row;

	UPROPERTY(Transient)
	TObjectPtr<UWidget> Card;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> Caption;

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> DiagramBox;

	UPROPERTY(Transient)
	TObjectPtr<UImage> Diagram;

	/** The picture and the view buttons over it. */
	UPROPERTY(Transient)
	TObjectPtr<UOverlay> DiagramLayer;

	UPROPERTY(Transient)
	TObjectPtr<UButton> Button;

	/** One per view, in Views' order, and what each one's click calls. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UButton>> ViewButtons;

	UPROPERTY(Transient)
	TArray<TObjectPtr<class URammsViewButtonHandler>> ViewHandlers;

	/** The object that implements IRammsVirtualViews, looked for again every second. */
	TWeakObjectPtr<UObject> Provider;

	UPROPERTY(Transient)
	TArray<FRammsVirtualView> Views;

	FName ActiveView;

	/** The engine panels (RAMMS_Panel) to keep clear of, and the top bar's settings gear. */
	TArray<TWeakObjectPtr<class URammsInteractionPanelBase>> Panels;
	TWeakObjectPtr<UWidget>									TopBar;
	float													FindAgainIn = 0.0f;
	float													PollActiveIn = 0.0f;

	float BottomOffset = 0.0f;
	float TopLimit = 0.0f;
	/** The picture's size on the card now, and its width / height. */
	float DiagramHeight = 0.0f;
	float DiagramAspect = 0.6f;

	FVector2D LaidOutSize = FVector2D::ZeroVector;
	float LaidOutBottom = -1.0f;
	float LaidOutTop = -1.0f;
	float LaidOutAspect = -1.0f;
	bool  bSide = false;

	TSharedPtr<class FRammsViewOutsidePressWatcher> PressWatcher;

	bool bMenuOpen = false;
	bool bButtonShown = false;
};
