// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/RammsBaseWidget.h"
#include "RammsControlTypes.h"
#include "RammsControlRow.generated.h"

class URammsAxisControl;
class URammsButton;
class UButton;
class UHorizontalBox;
class UTextBlock;
class UBorder;
class URammsControlRow;

/** One choice of a segmented Enum row: carries its index to the row when its button is clicked. */
UCLASS()
class RAMMSUI_API URammsControlRowChoice : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<URammsControlRow> Row;
	int32							 Index = 0;
};

/**
 * One control of a control surface, rendered from its FRammsControlAxis:
 *
 *  - Position / Velocity  -> URammsAxisControl (label, value, reset, slider, +/-)
 *  - Continuous (unpaired) -> label + hold buttons (- / +) that set the axis
 *                            while pressed and release it on let-go
 *  - Action                -> URammsButton
 *  - Enum                  -> label, the active choice, < / > steppers (no
 *                            steppers when read-only)
 *  - Text                  -> label over the words, wrapped, coloured by the
 *                            control's severity (ERammsControlTextSeverity)
 *
 * In the Sim look (ERammsHudLook, from the theme the row has when Setup runs)
 * the same controls take less room and show more of their state:
 *
 *  - Position / Velocity  -> one line; the live reading is a mark on the
 *                            slider's track rather than a second number
 *  - Enum                  -> Off / On is a switch; up to four choices are a
 *                            segmented control with every choice visible;
 *                            more keep the steppers
 *  - Action                -> a button as wide as its place (the panel sets
 *                            actions side by side), filled or red when the
 *                            HUD settings name it a primary or a danger control
 *  - read-only 0..1        -> Yes / No
 *
 * Every label and value wraps within the space its row gives it and is clipped
 * to it (a Position / Velocity row's own label and value too: URammsAxisControl),
 * so a long one makes the row taller rather than drawing over its neighbours.
 * Not an Action row's name, which sizes its button: URammsButton lays its label
 * out unconstrained, and a wrapping one there folds narrow with room to spare.
 *
 * Owns its delegate handlers (it knows its Id, sink and source), so the
 * panel just lays rows out and calls Refresh for readback.
 */
UCLASS(meta = (DisplayName = "Ramms Control Row"))
class RAMMSUI_API URammsControlRow : public URammsBaseWidget
{
	GENERATED_BODY()

public:
	/**
	 * The range a widget should DISPLAY for an axis, as opposed to the range
	 * the sink enforces.
	 *
	 * A non-increasing range means "defer to the backend", which is a perfectly
	 * good answer for a sink and useless for anything that has to lay out a
	 * control: a slider cannot be drawn between two equal numbers, and a pad
	 * mapping built on one puts every value in the same pixel. Units give a
	 * sensible span to draw instead. It shapes presentation only -- the sink
	 * still does not clamp to it.
	 *
	 * Static and public because the pad needs the same answer the row does, and
	 * two copies of this rule would drift.
	 */
	UFUNCTION(BlueprintPure, Category = "Control")
	static FVector2D DisplayRangeFor(const FRammsControlAxis& Axis);
	/** Bind this row to a control on a sink. Builds the row's widgets. */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void Setup(UObject* InSink, const FRammsControlAxis& InAxis, ERammsControlSource InSource);

	/** Pull the live value into the display (skipped briefly after user input). */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void Refresh();

	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FName GetControlId() const { return Axis.Id; }

	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FRammsControlAxis GetAxis() const { return Axis; }

	/**
	 * A control's name as the Sim look shows it. A name with no capital in it is
	 * an identifier ("dw main plate l"), not one written for a reader: it gets a
	 * capital, and a trailing side letter becomes "(L)" / "(R)". Any other name
	 * is returned as it is.
	 */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	static FText SimLabel(const FText& Label);

	/** A Text row's severity as last read (ERammsControlTextSeverity as a number); 0 for any other row. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	int32 GetTextSeverity() const { return TextValue ? TextSeverity : 0; }

	/** A Text row's words as last read; empty for any other row. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	FText GetTextWords() const;

	/** As if choice Index of an Enum row were picked. */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SelectEnum(int32 Index);

	/** An Enum row's active choice as last read, or -1. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	int32 GetEnumIndex() const { return ShownEnumIndex; }

	/** The slider's value (the target it shows), for Position / Velocity rows. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	float GetTargetValue() const;

	/** An Action row's button takes a click now: in the Sim look it is drawn disabled where the HUD settings' tray
	 *  conditions (URammsControlHUDSettings::TrayConditions: their WhenValues) say it has nothing to do, as the tray's
	 *  button is. Never hidden (the tray's ShowValues are the tray's). True for any other row. */
	UFUNCTION(BlueprintPure, Category = "Control Surface")
	bool IsActionEnabled() const;

	// --- Scripted interaction (tests, demos, remote UIs) -----------------------

	/** As if the slider were moved to Value (Position / Velocity rows). */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SimulateValue(float Value);

	/** As if the action button were clicked -- but as a call (IRammsControlSink::TriggerAction), not a click at the
	 *  robot's own controls: a robot's stops do not count it as a person (it may set a stop, not undo a person's). */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SimulateAction();

	/** As if the + (or -) hold button were pressed (Continuous rows). */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SimulateHold(bool bPlus);

	/** As if a hold button were released. */
	UFUNCTION(BlueprintCallable, Category = "Control Surface")
	void SimulateRelease();

	/** Value a hold button pushes (Continuous axes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float HoldValue = 1.0f;

	/** Fixed width of the changing-number columns (live readback, rate value),
	 *  so a sign flip or an extra digit never re-lays out the row and panel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float ValueColumnWidth = 76.0f;

	/** Seconds after a user edit during which readback leaves the widget alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Control Surface")
	float ReadbackHoldOff = 0.75f;

	virtual void ApplyStyle_Implementation() override;
	virtual void NativeDestruct() override;

protected:
	virtual void	 BuildWidgetTree() override;
	virtual void	 ResetCachedWidgets() override;
	virtual UWidget* GetRootWidgetForValidation() override;

private:
	UFUNCTION()
	void OnAxisValue(float NewValue);
	UFUNCTION()
	void OnActionClicked();
	UFUNCTION()
	void OnPlusPressed();
	UFUNCTION()
	void OnPlusReleased();
	UFUNCTION()
	void OnMinusPressed();
	UFUNCTION()
	void OnMinusReleased();
	UFUNCTION()
	void OnEnumPrevClicked();
	UFUNCTION()
	void OnEnumNextClicked();
	UFUNCTION()
	void OnToggleClicked();

	/** Step an Enum control's index, wrapping, and send it. */
	void StepEnum(int32 Delta);

	void	 SetAxis(float Value);
	void	 ReleaseAxis();
	FText	 UnitsText() const;
	int32	 Decimals() const;
	UButton* MakeHoldButton(const TCHAR* Name, const TCHAR* Label, UTextBlock*& OutLabel);

	UPROPERTY(Transient)
	TObjectPtr<UObject> Sink;

	UPROPERTY(Transient)
	FRammsControlAxis Axis;

	ERammsControlSource Source = ERammsControlSource::Touch;
	double				LastUserInputTime = -1000.0;
	bool				bRefreshing = false;
	/** A hold button is down: the axis is ours until released (or we go away). */
	bool bHoldActive = false;

	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> RootBox;
	UPROPERTY(Transient)
	TObjectPtr<URammsAxisControl> AxisControl;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> LiveLabel;
	UPROPERTY(Transient)
	TObjectPtr<URammsButton> ActionButton;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> RateLabel;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> RateValue;

	/** Shows the active choice of an Enum control. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> EnumValue;
	/** Shows the words of a Text control. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> TextValue;
	/** The Text control's severity as last read (ERammsControlTextSeverity), for its colour. */
	uint8 TextSeverity = 0;
	void  ApplyTextColour();
	/** Position / Velocity rows: the live readback, separate from the slider's target. */
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> LiveValue;
	/** A target has been commanded through this row (the slider shows it). */
	bool bHasTarget = false;
	/** The slider was seeded once from the live pose. */
	bool bTargetSeeded = false;
	void RefreshInternal(bool bPeriodic);
	// --- Sim look ---------------------------------------------------------------

	/** The row was built for the Sim look (the theme it had at Setup). */
	bool bSimRow = false;
	/** Sim look, an Action row: the tray's conditions for it (URammsControlHUDSettings::TrayConditions) whose deciding
	 *  control the robot has and reads back, with that control, as the row was set up. */
	struct FActionCondition
	{
		FName			  When;
		TArray<int32>	  Values;
		FString			  WhyNot;
		FRammsControlAxis WhenAxis;
	};
	TArray<FActionCondition> ActionConditions;
	/** Enable or disable an Action row's button by its conditions, as the tray does. */
	void RefreshActionConditions();
	/** An Enum row's choice as last shown, so its widgets change only when it does. */
	int32 ShownEnumIndex = -1;

	/** Segmented control or switch for an editable Enum of up to four choices. */
	void BuildChoiceRow(const FText& Label);
	/** Colour the segments / place the switch for the active choice. */
	void ApplyChoiceState();
	void StyleStepButton(UButton* Button) const;

	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsControlRowChoice>> Choices;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> SegmentBacks;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> SegmentLabels;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> SegmentFrame;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> ToggleTrack;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> ToggleKnob;

	UPROPERTY(Transient)
	TObjectPtr<UButton> MinusButton;
	UPROPERTY(Transient)
	TObjectPtr<UButton> PlusButton;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MinusLabel;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> PlusLabel;
};
