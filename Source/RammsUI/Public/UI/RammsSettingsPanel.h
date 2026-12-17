// RammsSettingsPanel.h
//
// The settings panel the top bar's gear opens: a card over a dimmed screen, most of the screen in
// portrait and in landscape, scrolling when its sections do not fit. A tap on the dimmed area, the
// close button, Escape or the gamepad's back button closes it.
//
// Its last row has "Quit <project>", which asks first: a small dialog over the panel, Cancel or
// Quit. A tap off the dialog, Escape or back cancels it; Quit ends the app (UKismetSystemLibrary::
// QuitGame), which in the editor ends the play session.
//
// Under the projection method, while "3D depth" is selected, three sliders set the 3D depth mesh's
// limits: its longest triangle edge (longer ones, stretched across jumps in depth, are dropped) and
// its nearest and farthest depth. Its Zoom section turns the zoom button and double-tap-and-drag
// zoom on and off.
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
class URammsSettingsSubsystem;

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

	/** Ask whether to quit the app: the dialog the panel's Quit button opens. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ShowQuitConfirm();

	/** Dismiss that dialog without quitting. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void HideQuitConfirm();

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool IsQuitConfirmOpen() const;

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

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetDarkBackgroundControl() const { return DarkBackgroundControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPGMStretchControl() const { return PGMStretchControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPGMMinDepthControl() const { return PGMMinDepthControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPGMMaxDepthControl() const { return PGMMaxDepthControl; }

	/** Whether the 3D depth rows are showing (the depth range is while "3D depth" or "Point cloud" is
	 *  selected, the edge limit only for "3D depth"). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool ArePGMRowsShown() const;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetPGMDetailControl() const { return PGMDetailControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetDepthLightingControl() const { return DepthLightingControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPointSizeControl() const { return PointSizeControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetPointDensityControl() const { return PointDensityControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetPointColorControl() const { return PointColorControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetRoundPointsControl() const { return RoundPointsControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPointGrowControl() const { return PointGrowControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPointFadeStartControl() const { return PointFadeStartControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPointFadeLengthControl() const { return PointFadeLengthControl; }

	/** Whether the point cloud rows are showing (they are while "Point cloud" is selected). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool ArePointRowsShown() const;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetOrbitPointControl() const { return OrbitPointControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetDepthSheetImageControl() const { return DepthSheetImageControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetMapControl() const { return MapControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetMapTwoSidedControl() const { return MapTwoSidedControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetMapStyleControl() const { return MapStyleControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetMapColourControl() const { return MapColourControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetMapFlatColourControl() const { return MapFlatColourControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetMapFlatOpacityControl() const { return MapFlatOpacityControl; }

	/** Whether the Flat map's colour slider is shown (the map on, and Flat). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool IsMapFlatColourRowShown() const;

	/** Whether the Muted map's colour slider is shown (the map on, and Muted). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool IsMapColourRowShown() const;

	/** Whether the map's both-sides row is showing (it is while the map is on). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool AreMapRowsShown() const;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetTurntableControl() const { return TurntableControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetTurntableSpeedControl() const { return TurntableSpeedControl; }

	/** Whether the turntable speed row is showing (it is while the turntable is on). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool AreTurntableRowsShown() const;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetEllipsoidTopControl() const { return EllipsoidTopControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSlider* GetPlaneSizeControl() const { return PlaneSizeControl; }

	/** Whether the ellipsoid rows are showing (they are while "Ellipsoid" is selected). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool AreEllipsoidRowsShown() const;

	/** Whether the plane rows are showing (they are while "Plane" is selected). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool ArePlaneRowsShown() const;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetZoomButtonControl() const { return ZoomButtonControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetViewButtonControl() const { return ViewButtonControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetArmControlsControl() const { return ArmControlsControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetCameraPosesControl() const { return CameraPosesControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetZoomGestureControl() const { return ZoomGestureControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetTapOffControl() const { return TapOffControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSwitch* GetRobotOverlayControl() const { return RobotOverlayControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetOverlayFitControl() const { return OverlayFitControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetBoxStyleControl() const { return BoxStyleControl; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsSegmented* GetZoneStyleControl() const { return ZoneStyleControl; }

	/** Whether Reset and Quit are stacked (the card too narrow for them side by side). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool AreActionsStacked() const { return bActionsStacked; }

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
	void HandleQuitClicked();

	UFUNCTION()
	void HandleQuitCancelled();

	UFUNCTION()
	void HandleQuitConfirmed();

	UFUNCTION()
	void HandleSettingChanged(FName SettingName);

	void		  BuildContent(UVerticalBox* Sections);
	void		  BuildQuitDialog(class UOverlay* Root);
	UButton*	  MakeTextButton(FName Name, const FText& Label, const FLinearColor& Fill, const FLinearColor& Hover, const FLinearColor& Pressed, float MinWidth);
	UVerticalBox* AddSection(UVerticalBox* Sections, const FText& Title);
	/** Add a row (and the divider above it, if any); returns both, the row last, for hiding it. */
	TArray<UWidget*> AddRow(UVerticalBox* Section, const FText& Title, const FText& Description, UWidget* Control, bool bControlBelow);
	UTextBlock*	  AddInfoRow(UVerticalBox* Section, const FText& Title, const FText& Value);
	void		  AddStatusRow(UVerticalBox* Section, const FText& Title);
	/** The line between rows of a section; null above its first row. */
	UWidget*	  AddDivider(UVerticalBox* Section);
	UTextBlock*	  MakeText(const FText& Text, float Size, FName Typeface, const FLinearColor& Colour, bool bWrap = false);
	void		  UpdateProjectionHint();
	/** Show each method's rows while it is selected, and hide them otherwise. */
	void		  UpdatePGMRows();
	/** Show the map's both-sides row while the map is on, and hide it otherwise. */
	void		  UpdateMapRows();
	/** Show the turntable speed row while the turntable is on, and hide it otherwise. */
	void		  UpdateTurntableRows();
	URammsSettingsSlider* MakePGMSlider(const TArray<float>& Steps, TFunction<void(URammsSettingsSubsystem*, float)> Set);
	void		  UpdateLayout();
	/** Reset and Quit side by side when the card's content is at least this wide, else stacked. */
	void		  LayoutActions(float ContentWidth);
	void		  ApplyShown();
	/** Read the servers' state again and show it (every StatusInterval while open). */
	void RefreshConnections();

	UPROPERTY(Transient)
	TObjectPtr<UButton> Scrim;

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> CardBox;

	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> Scroll;

	/** The quit dialog and its dimmed backdrop, over the card; collapsed until Quit is pressed. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> QuitLayer;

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
	TObjectPtr<URammsSettingsSwitch> DarkBackgroundControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PGMStretchControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PGMMinDepthControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PGMMaxDepthControl;

	/** The 3D depth rows and their dividers, shown for "3D depth" and "Point cloud". */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> PGMRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> PGMDetailControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> DepthLightingControl;

	/** Of PGMRows, those shown only for "3D depth" (the edge limit, the detail). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> MeshOnlyRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PointSizeControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> PointDensityControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> PointColorControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> RoundPointsControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PointGrowControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PointFadeStartControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PointFadeLengthControl;

	/** The point cloud rows and their dividers, shown for "Point cloud" and the splats. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> PointRows;

	/** "Legacy depth view", shown only for "3D depth". */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> DepthStyleRows;
	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> LegacyDepthControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> ZoomButtonControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> ViewButtonControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> ArmControlsControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> CameraPosesControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> ZoomGestureControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> OrbitPointControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> DepthSheetImageControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> MapControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> MapTwoSidedControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> MapStyleControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> MapColourControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> MapFlatColourControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> MapFlatOpacityControl;

	/** The Flat map's colour slider's row: shown only while the map is on and Flat. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> MapFlatColourRows;

	/** The Muted map's colour slider's row: shown only while the map is on and Muted. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> MapColourRows;

	/** The map's both-sides row and its divider, shown only while the map is on. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> MapRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> TurntableControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> TurntableSpeedControl;

	/** The turntable speed row and its divider, shown only while the turntable is on. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> TurntableRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> EllipsoidTopControl;

	/** The ellipsoid's rows and their dividers, shown only for "Ellipsoid". */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> EllipsoidRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSlider> PlaneSizeControl;

	/** The plane's rows and their dividers, shown only for "Plane". */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWidget>> PlaneRows;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> TapOffControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSwitch> RobotOverlayControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> OverlayFitControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> BoxStyleControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> ZoneStyleControl;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> AddressText;

	/** Reset and Quit, in a row or a column: one is used, as the card's width allows. */
	UPROPERTY(Transient)
	TObjectPtr<class UHorizontalBox> ActionsRow;

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> ActionsColumn;

	UPROPERTY(Transient)
	TObjectPtr<UButton> ResetButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> QuitButton;

	bool bActionsStacked = false;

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
