// RammsSettingsPanel.h
//
// The settings panel the top bar's gear opens: a card over a dimmed screen, most of the screen in
// portrait and in landscape, scrolling when its sections do not fit. A tap on the dimmed area, the
// close button, Escape or the gamepad's back button closes it.
//
// Its Connections section shows, live while it is open, the Remote Control HTTP and WebSocket
// servers and the RMSS stream server (RammsConnectionStatus): for debugging a link that does not work.
//
// It is built in code from URammsSettingsControls, so there is no asset to keep in step, and it reads
// and writes URammsUserSettings through URammsSettingsSubsystem, which owns it and puts it on the
// viewport above the HUD.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsSettingsPanel.generated.h"

class UBorder;
class UButton;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class URammsSettingsSegmented;
class URammsSettingsSlider;
class URammsSettingsSwitch;

UCLASS(NotBlueprintable)
class RAMMSUI_API URammsSettingsPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Fade and slide in. Called by URammsSettingsSubsystem after adding it to the viewport. */
	void Open();

	/** Fade out, then leave the viewport. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void Close();

	/** Cancel a close in progress. */
	void Reopen();

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool IsClosing() const { return bClosing; }

	/** Show the current values (after a reset, or a change made elsewhere). Instant: the switches
	 *  jump rather than slide, for when the panel opens. */
	void SyncFromSettings(bool bInstant = true);

	// For tests and tools: the controls, by setting.
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetProjectionControl() const { return ProjectionControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetHoldControl() const { return HoldControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetFadeControl() const { return FadeControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetLabelsControl() const { return LabelsControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetScaleControl() const { return ScaleControl; }

	/** The card's size in Slate units, as last laid out (zero before the first tick). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	FVector2D GetCardSize() const { return CardSize; }

protected:
	virtual void   NativeOnInitialized() override;
	virtual void   NativeConstruct() override;
	virtual void   NativeDestruct() override;
	virtual void   NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	// Anything that reaches the panel itself (the card's padding, its text) stops here: unhandled, it
	// would fall through to the game viewport and could tap the 3D scene behind the card.
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent) override;
	virtual FReply NativeOnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent) override;
	virtual FReply NativeOnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent) override;
	virtual FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	UFUNCTION()
	void HandleScrimClicked();

	UFUNCTION()
	void HandleCloseClicked();

	UFUNCTION()
	void HandleResetClicked();

	UFUNCTION()
	void HandleSettingChanged(FName SettingName);

	void		  BuildContent(UVerticalBox* Sections);
	UVerticalBox* AddSection(UVerticalBox* Sections, const FText& Title);
	void		  AddRow(UVerticalBox* Section, const FText& Title, const FText& Description, UWidget* Control, bool bControlBelow);
	UTextBlock*	  AddInfoRow(UVerticalBox* Section, const FText& Title, const FText& Value);
	void		  AddStatusRow(UVerticalBox* Section, const FText& Title);
	void		  AddDivider(UVerticalBox* Section);
	UTextBlock*	  MakeText(const FText& Text, float Size, FName Typeface, const FLinearColor& Colour, bool bWrap = false);
	void		  UpdateProjectionHint();
	void		  UpdateLayout();
	void		  ApplyShown();
	/** Read the servers' state again and show it (every StatusInterval while open). */
	void RefreshConnections();

	UPROPERTY(Transient)
	TObjectPtr<UButton> Scrim;

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> CardBox;

	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> Scroll;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> ProjectionControl;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> ProjectionHint;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> HoldControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> FadeControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> LabelsControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> ScaleControl;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> AddressText;

	// The Connections rows, in RammsConnectionStatus::Describe's order.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> StatusDots;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> StatusStates;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> StatusDetails;

	/** Seconds to the next RefreshConnections. */
	float StatusRefreshIn = 0.0f;

	/** Rows added to the current section so far, for the dividers between them. */
	int32 RowsInSection = 0;

	/** 0 hidden .. 1 shown; eased toward 1 while open and 0 while closing. */
	float Shown = 0.0f;
	bool  bClosing = false;

	/** The viewport size (Slate units) the card was last laid out for. */
	FVector2D LaidOutFor = FVector2D::ZeroVector;
	FVector2D CardSize = FVector2D::ZeroVector;
};
