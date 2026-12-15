// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/RammsBaseWidget.h"
#include "RammsControlTypes.h"
#include "UI/RammsFloatingPanelContent.h"
#include "RammsControlSurfacePanel.generated.h"

class UBorder;
class UScrollBox;
class UTextBlock;
class UVerticalBox;
class URammsCollapsibleContainer;
class URammsControlRow;
class URammsSurfaceJoystick;

class URammsControlSurfacePanel;

/** A tab of the robot panel (Sim look): its button, and the page of groups it shows. */
UCLASS()
class RAMMSUI_API URammsPanelTabEntry : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<URammsControlSurfacePanel> Panel;
	FName									  Name;

	UPROPERTY(Transient)
	TObjectPtr<class UButton> Button;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> Label;
	/** A dot beside the label while a status under this tab wants attention. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> Badge;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> Underline;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> Page;
	/** Every control on this tab's page, the ones drawn as a stick or a pad included. */
	TArray<FName> ControlIds;
	/** The rows on this tab's page, for its badge. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsControlRow>> Rows;
};

/**
 * Renders a robot's control surface, entirely from its description: one
 * collapsible section per group; a joystick for each pair of Continuous axes
 * (drive, arm move, camera orbit — the lower-Order axis is the vertical one),
 * hold buttons for lone rate axes, a slider row (URammsAxisControl) for
 * Position / Velocity targets, a button per Action. Readback values are
 * pulled at ReadbackInterval. No robot-specific code: whatever the surface
 * describes appears, and the panel rebuilds when the surface's version
 * changes (a contributor added, a motor registry loaded).
 *
 * The surface is found through URammsUISubsystem's registry (first one, or
 * by TargetRobotName) unless TargetSurface is set.
 */
UCLASS(meta = (DisplayName = "Ramms Control Surface Panel"))
class RAMMSUI_API URammsControlSurfacePanel : public URammsBaseWidget, public IRammsFloatingPanelContent
{
	GENERATED_BODY()

public:
	/** Object implementing IRammsControlSurfaceProvider + IRammsControlSink. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	TObjectPtr<UObject> TargetSurface;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	bool bAutoFindSurface = true;

	/** With bAutoFindSurface: prefer the registered surface with this robot name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	FString TargetRobotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	ERammsControlSource Source = ERammsControlSource::Touch;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface", meta = (ClampMin = "0.02"))
	float ReadbackInterval = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	bool bShowRobotName = true;

	/** Groups start collapsed except these. Empty = all expanded. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	TArray<FName> ExpandedGroups;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float JoystickRadius = 56.0f;

	/** The panel fills its slot; this keeps rows readable in a narrow one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float MinPanelWidth = 360.0f;

	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SetTargetSurface(UObject* Surface);

	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void Rebuild();

	UFUNCTION(BlueprintPure, Category = "Control Surface")
	UObject* GetTargetSurface() const { return TargetSurface; }

	/** The row rendering a control, if any (tests, decorations). */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	URammsControlRow* FindRow(FName ControlId) const;

	/** The joystick rendering a paired axis, if any. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	URammsSurfaceJoystick* FindJoystick(FName ControlId) const;

	UFUNCTION(BlueprintPure, Category = "Control Surface")
	int32 GetRowCount() const { return Rows.Num(); }

	// --- Sim look: tabs ---------------------------------------------------------

	/** Show Tab's page (Sim look). Unknown names are ignored. */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SelectTab(FName Tab);

	/** The tab on show, or None in the Classic look. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FName GetSelectedTab() const { return bBuiltSim ? ShownTab : NAME_None; }

	/** The tab last picked, which the panel shows again whenever the robot has it (it may not, now). */
	FName GetPickedTab() const { return SelectedTab; }

	/** The tabs, in order (empty in the Classic look). */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	TArray<FName> GetTabNames() const;

	/** The tab whose page holds ControlId (as a row, or as half of a stick or a pad), or None. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FName FindTabOfControl(FName ControlId) const;

	/** Vertical scroll position of the groups list (tests). */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	float GetScrollOffset() const;

	/** Scrollable extent: X = the groups list's allotted height, Y = its scroll offset at the end (0 = nothing to scroll). */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FVector2D GetScrollExtent() const;

	virtual void   NativeConstruct() override;
	virtual void   NativeDestruct() override;
	virtual void   NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void   ApplyStyle_Implementation() override;

	/** Pixels the groups list scrolls per wheel notch. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float WheelScrollStep = 48.0f;

	/** Allotted / desired sizes of the groups and joysticks (tests, layout diagnostics). */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	TArray<FString> GetLayoutReport() const;

	/** Scroll the groups list to an absolute offset (tests). */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SetScrollOffset(float Offset);

	// IRammsFloatingPanelContent: the robot's name on the title bar; hosted,
	// no frame or title of its own.
	virtual FText GetFloatingTitle() const override;
	virtual void  SetHostedInFloatingPanel(bool bHosted) override;

protected:
	virtual void	 BuildWidgetTree() override;
	virtual void	 ResetCachedWidgets() override;
	virtual UWidget* GetRootWidgetForValidation() override;

private:
	UFUNCTION()
	void OnRegistryChanged(UObject* Provider, bool bRegistered);

	/** Its frame and title, as hosted (a floating panel's) or not. */
	void ApplyChrome();

	bool bHostedInFloatingPanel = false;

	bool ResolveSurface();
	void BuildGroup(FName Group, const TArray<FRammsControlAxis>& Axes);

	UPROPERTY(Transient)
	TObjectPtr<UBorder> PanelBorder;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> MainVBox;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> GroupsScroll;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> GroupsVBox;
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsCollapsibleContainer>> Groups;
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsControlRow>> Rows;
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsSurfaceJoystick>> Joysticks;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class URammsSurfacePositionPad>> Pads;
	/** The joysticks' and pads' captions (styled with the rows). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> Captions;

	/** Lays a group's child out: inset from the group's edges. */
	static void InsetInGroup(UWidget* Child, float Top = 2.0f, float Bottom = 2.0f);

	// --- Sim look ---------------------------------------------------------------

	/** The rows were built for the Sim look (the theme's, when Rebuild ran). */
	bool bBuiltSim = false;
	/** The tab the user picked. Kept across rebuilds, and while the robot does not have it. */
	FName SelectedTab;
	/** The tab on show: SelectedTab while the robot has it, the first tab otherwise. */
	FName ShownTab;

	UPROPERTY(Transient)
	TObjectPtr<class UWrapBox> TabBar;
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsPanelTabEntry>> TabEntries;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> SectionLabels;

	void BuildSimTabs(const struct FRammsControlSurface& Surface, const TArray<FName>& GroupOrder);
	void BuildSimGroup(URammsPanelTabEntry* Tab, FName Group, const TArray<FRammsControlAxis>& Axes, bool bHeading);
	/** A pair of axes as a joystick or a pad, captioned, in a cell the caller places. Null when Axis is not half of a pair. */
	UWidget* MakePairCell(const FRammsControlAxis& Axis, const TArray<FRammsControlAxis>& Axes, TSet<FName>& Consumed, TArray<FName>& OutIds);
	void	 StyleTabs();
	void	 RefreshTabBadges();
	/** A caption for a joystick or pad: small, secondary, wrapping. */
	UTextBlock* MakeCaption(const FText& Text);

	int32 BuiltVersion = -1;
	float ReadbackAccum = 0.0f;
	bool  bSubscribed = false;
};
