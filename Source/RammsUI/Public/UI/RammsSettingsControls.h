// RammsSettingsControls.h
//
// The controls the settings panel is made of: an on/off switch, a segmented choice and a stepped
// slider. Built in code, styled after the HUD they sit on (see RammsSettingsTheme.h), and sized for a
// finger: a tablet in portrait is what they are first for.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsSettingsControls.generated.h"

class UBorder;
class UButton;
class UHorizontalBox;
class USizeBox;
class USlider;
class UTextBlock;
class UUniformGridPanel;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnRammsSettingsBoolChanged, bool);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnRammsSettingsIndexChanged, int32);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnRammsSettingsValueCommitted, float);

/** An on/off switch: a pill track with a knob that slides across. */
UCLASS(NotBlueprintable)
class RAMMSUI_API URammsSettingsSwitch : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Set the state. Animates unless bInstant (the first sync when the panel opens is instant). */
	void SetIsOn(bool bOn, bool bInstant = false);

	bool IsOn() const { return bIsOn; }

	/** Fires when the user flips it (not when SetIsOn is called). */
	FOnRammsSettingsBoolChanged OnChanged;

	/** For tests: flip it as a tap would. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SimulateTap() { HandleClicked(); }

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UFUNCTION()
	void HandleClicked();

	void ApplyPosition();

	UPROPERTY(Transient)
	TObjectPtr<UButton> Button;

	UPROPERTY(Transient)
	TObjectPtr<UBorder> Track;

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> Knob;

	bool bIsOn = false;
	/** Where the knob is, 0 (off) to 1 (on); eased toward bIsOn. */
	float Position = 0.0f;
};

/** Forwards one segment's click with its index (UButton's OnClicked carries none). */
UCLASS()
class URammsSettingsSegmentClick : public UObject
{
	GENERATED_BODY()

public:
	int32										  Index = 0;
	TWeakObjectPtr<class URammsSettingsSegmented> Owner;

	UFUNCTION()
	void HandleClicked();
};

/**
 * A row of mutually exclusive choices, the chosen one filled. When the labels do not fit side by side
 * (a larger interface size, more choices), the choices go into two columns, and into one if even two
 * do not fit: every label stays whole and readable rather than being squeezed or overlapping.
 */
UCLASS(NotBlueprintable)
class RAMMSUI_API URammsSettingsSegmented : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOptions(const TArray<FText>& Labels);

	/** Select a choice without firing OnSelectionChanged. */
	void SetSelectedIndex(int32 Index);

	int32 GetSelectedIndex() const { return SelectedIndex; }

	int32 GetNumOptions() const { return Buttons.Num(); }

	/** For tests: how many choices sit side by side now (all of them, 2 or 1). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	int32 GetColumns() const { return Columns; }

	/** Fires when the user picks a different choice. */
	FOnRammsSettingsIndexChanged OnSelectionChanged;

	/** For tests: pick a choice as a tap would. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SimulateTap(int32 Index) { HandleSegment(Index); }

	void HandleSegment(int32 Index);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void StyleSegments();

	/** Put each choice in its cell for this many columns. */
	void ArrangeColumns(int32 InColumns);

	/** The width a choice needs: its widest label (in the chosen, heavier weight) and a margin. */
	float GetCellWidthNeeded() const;

	UPROPERTY(Transient)
	TObjectPtr<UUniformGridPanel> Grid;

	int32 Columns = 0;

	/** The width the columns were last chosen for; they are chosen again when it changes. */
	float LaidOutWidth = -1.0f;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UButton>> Buttons;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> Labels;

	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsSettingsSegmentClick>> Clicks;

	int32 SelectedIndex = INDEX_NONE;
};

/**
 * A slider over a fixed list of values, with the value written beside it. It reports the value when
 * the finger lifts (OnCommitted), not while dragging: a setting such as the interface size resizes
 * the very slider under the finger, and must not do so mid-drag.
 */
UCLASS(NotBlueprintable)
class RAMMSUI_API URammsSettingsSlider : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The values it steps through, in order, and how to write one. */
	void Setup(const TArray<float>& InValues, TFunction<FText(float)> InFormat);

	/** Show the step nearest Value, without firing OnCommitted. */
	void SetValue(float Value);

	/**
	 * Put a round swatch beside the value, coloured by Colour for the value shown: it follows the
	 * thumb while dragging, so a colour can be seen before it is chosen.
	 */
	void SetSwatch(TFunction<FLinearColor(float)> InColour);

	/** The value's width at least this: wide enough for the longest, the track keeps its length as it changes. */
	void SetValueMinWidth(float Width);

	float GetValue() const;

	FOnRammsSettingsValueCommitted OnCommitted;

	/** For tests: commit the value at Index as a drag ending there would. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SimulateCommitIndex(int32 Index);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UFUNCTION()
	void HandleValueChanged(float SliderValue);

	UFUNCTION()
	void HandleCaptureBegin();

	UFUNCTION()
	void HandleControllerCaptureBegin();

	UFUNCTION()
	void HandleCaptureEnd();

	void ShowIndex(int32 Index);
	void Commit();

	UPROPERTY(Transient)
	TObjectPtr<USlider> Slider;

	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> FillRow;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> ValueText;

	UPROPERTY(Transient)
	TObjectPtr<class USizeBox> ValueBox;

	/** SetSwatch's dot, and what colours it. */
	UPROPERTY(Transient)
	TObjectPtr<class UBorder> Swatch;

	TFunction<FLinearColor(float)> SwatchColour;

	TArray<float>			Values;
	TFunction<FText(float)> Format;
	int32					ShownIndex = 0;
	int32					CommittedIndex = INDEX_NONE;
	bool					bCapturing = false;
	/** The capture is the mouse's or a finger's (not a controller's), so losing it ends the drag. */
	bool bPointerCapture = false;
	/** How long the slider has been without the capture its drag began with. */
	float CaptureMissingSeconds = 0.0f;
	/** Seconds left before a change made without a capture (a key, a touch drag the slider did not
	 *  capture) is committed; negative: nothing pending. */
	float PendingCommitSeconds = -1.0f;
};
