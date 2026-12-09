// RammsInteractionPanelBase.h

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "RammsInteractionPanelBase.generated.h"

class FJsonObject;
class UHorizontalBox;
class UPanelWidget;
class URichTextBlock;
class UScrollBox;
class UVerticalBox;

/**
 * The C++ side of RAMMS_Panel: shows the bridge's InteractionPanel payload (rammp-UI-bridge
 * USER_INPUT_JSON_SCHEMA.md 6) and changes only what a new payload changes.
 *
 * - The same payload again -- the same JSON, whatever its key order or spacing -- changes nothing.
 *   No text is set again and no button is rebuilt, so a button under a finger or the mouse, and the
 *   message's scroll position, stay as they are. Producers resend panels as a matter of course (the
 *   orchestrator when it takes the UI back, an engine on every progress tick), and every resend used
 *   to rebuild the buttons and reset the texts, which flickered.
 * - Otherwise the title, the message and the progress are each set only if they changed, and a button
 *   widget is created only for a button that is new: an unchanged button keeps its widget, hover and
 *   press included.
 * - The buttons are laid out in rows, in order: as many to a row as fit with every label at
 *   MinLabelScale of its own size or more (each button MinButtonWidth wide at least, MaxButtonsPerRow
 *   at most), the rows made even when they still fit that way. If that takes more than MaxButtonRows
 *   rows, labels may go down to CrowdedLabelScale to take fewer, so the message keeps its room. Every
 *   label is then drawn at one scale, the largest at which all of them fit. They used to share one row
 *   whatever their number, each label scaled on its own into its 1/N of the width -- small, and a
 *   different size on every button.
 * - The message scrolls (SCROLL_Message) when it is longer than the panel has room for, and keeps its
 *   place while it is unchanged; a new message starts at the top.
 * - The title is never cut off: on one line while it fits, wrapped onto up to MaxTitleLines lines
 *   while that fits, and longer than that on one line that scrolls along by itself, pausing
 *   TitleScrollPause at each end. TXT_Name is put into a horizontal scroll box for that at run time.
 *
 * Bound by name to the designer widgets TXT_Name, TXT_Message, BOX_Commands, ProgressBar and
 * SCROLL_Message; any of them may be missing.
 */
UCLASS(Abstract)
class RAMMSUI_API URammsInteractionPanelBase : public UUserWidget
{
	GENERATED_BODY()

public:
	URammsInteractionPanelBase(const FObjectInitializer& ObjectInitializer);

	/**
	 * Show a panel payload. Returns whether anything on screen changed: false for the panel that is
	 * already up (sent again), and for a payload that is not a JSON object (which leaves the panel as
	 * it was).
	 */
	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Panel")
	bool ApplyPanelJson(const FString& PanelJson);

	/** How many buttons each row holds, top row first. Empty without buttons. */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	TArray<int32> GetButtonRowSizes() const { return RowSizes; }

	/** Button widgets created so far. A button that is unchanged in a new payload is not created again. */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	int32 GetButtonsCreated() const { return ButtonsCreated; }

	/** The scale every button label is drawn at now (1 = its own size). */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	float GetLabelScale() const { return LabelScale; }

	/** Each button label's own width, and the width the rows are laid out in (Slate units): what the rows are chosen from. */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	TArray<float> GetLabelWidths() const { return LabelWidths; }

	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	float GetButtonAreaWidth() const { return LaidOutWidth; }

	/**
	 * Whether the panel is on screen now: drawn within the last few frames and not faded out. Its
	 * rectangle (GetPaintSpaceGeometry) is then where it is drawn, entrance animation included. The
	 * zoom button (URammsZoomControl) keeps clear of it.
	 */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	bool IsShowing() const;

	/** How often the title or the message text has been set. */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	int32 GetTextUpdates() const { return TextUpdates; }

	/** For tests: how the title is laid out now: 0 not yet, 1 on one line, 2 wrapped, 3 scrolling. */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	int32 GetTitleLayout() const { return static_cast<int32>(TitleLayout); }

	/** For tests: how far the title is scrolled now, and how far it can be (Slate units). */
	UFUNCTION(BlueprintPure, Category = "Ramms Bridge|Panel")
	FVector2D GetTitleScroll() const;

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	/** The widget made for each button. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons")
	TSoftClassPtr<UUserWidget> ButtonClass;

	/**
	 * The struct variable on ButtonClass that a button reads its button_id, label and style from. It is
	 * filled from the button's JSON before the button is constructed, as an exposed-on-spawn pin would be.
	 */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons")
	FName ButtonStructVariable = TEXT("PanelButton");

	/** The text widget inside a button whose width says how wide the button has to be. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons")
	FName ButtonLabelWidget = TEXT("TXT_Button");

	/** Rich text the title is shown as; {title} is the payload's title. */
	UPROPERTY(EditAnywhere, Category = "Panel")
	FText TitleFormat;

	/** Rich text the message is shown as; {content} is the payload's message. */
	UPROPERTY(EditAnywhere, Category = "Panel")
	FText MessageFormat;

	/** No button is made narrower than this. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0"))
	float MinButtonWidth = 100.0f;

	/** No row holds more buttons than this, however short their labels. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "1"))
	int32 MaxButtonsPerRow = 4;

	/**
	 * How far a label may be scaled down to keep its button in a row, before the buttons take another
	 * row. RAMMS_Button's label font is large: at 0.6 it is about the size of the panel's message text.
	 */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0.1", ClampMax = "1"))
	float MinLabelScale = 0.6f;

	/** Rows beyond which labels may be made smaller (down to CrowdedLabelScale) to take fewer rows. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "1"))
	int32 MaxButtonRows = 3;

	/** How small labels may get to keep the buttons within MaxButtonRows. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0.1", ClampMax = "1"))
	float CrowdedLabelScale = 0.45f;

	/** Room a button needs beside its label: its padding and rounded ends. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0"))
	float ButtonLabelMargin = 40.0f;

	/** Space between two buttons in a row. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0"))
	float ButtonGap = 12.0f;

	/** Space between two rows. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0"))
	float RowGap = 12.0f;

	/** Space above the buttons, between them and the message (or the progress bar), while there are any. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "0"))
	float MessageButtonGap = 24.0f;

	/** A title longer than one line is wrapped onto up to this many; longer still, it scrolls on one line. */
	UPROPERTY(EditAnywhere, Category = "Panel|Title", meta = (ClampMin = "1"))
	int32 MaxTitleLines = 2;

	/** How fast a title too long to wrap scrolls along (Slate units a second); back to its start 3 times as fast. */
	UPROPERTY(EditAnywhere, Category = "Panel|Title", meta = (ClampMin = "1"))
	float TitleScrollSpeed = 100.0f;

	/** How long a scrolling title rests at its start and at its end (seconds), so each can be read. */
	UPROPERTY(EditAnywhere, Category = "Panel|Title", meta = (ClampMin = "0"))
	float TitleScrollPause = 2.0f;

	/** Width taken for the button area until it has been laid out. */
	UPROPERTY(EditAnywhere, Category = "Panel|Buttons", meta = (ClampMin = "1"))
	float FallbackButtonAreaWidth = 520.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Panel", meta = (BindWidgetOptional))
	TObjectPtr<URichTextBlock> TXT_Name;

	UPROPERTY(BlueprintReadOnly, Category = "Panel", meta = (BindWidgetOptional))
	TObjectPtr<URichTextBlock> TXT_Message;

	/** Holds the button rows. */
	UPROPERTY(BlueprintReadOnly, Category = "Panel", meta = (BindWidgetOptional))
	TObjectPtr<UPanelWidget> BOX_Commands;

	/** Shown while the payload has progress; its SetPercent function takes the 0-1 fraction. */
	UPROPERTY(BlueprintReadOnly, Category = "Panel", meta = (BindWidgetOptional))
	TObjectPtr<UUserWidget> ProgressBar;

	/** Around TXT_Message, so that a long message scrolls. */
	UPROPERTY(BlueprintReadOnly, Category = "Panel", meta = (BindWidgetOptional))
	TObjectPtr<UScrollBox> SCROLL_Message;

private:
	UUserWidget* CreateButton(const TSharedPtr<FJsonObject>& ButtonJson);
	float		 MeasuredLabelWidth(UUserWidget* Button) const;
	bool		 MeasureLabels();
	void		 ApplyLabelScale(float Width);
	float		 ButtonAreaWidth() const;
	TArray<int32> ChooseRows(float Width) const;
	TArray<int32> PackRows(float Width, float Scale) const;
	bool		  RowFits(float Width, int32 First, int32 Count, float Scale) const;
	void		 LayoutButtons(bool bForce);
	void		 SetProgressPercent(float Fraction);

	/** Put TXT_Name into TitleScroll, once. */
	void EnsureTitleScroll();
	/** A new title (or a new width): measure it on one line again, then choose how to lay it out. */
	void RestartTitleLayout();
	void TickTitle(float DeltaTime);

	enum class ETitleLayout : uint8
	{
		None,
		OneLine,
		Wrapped,
		Scrolling,
	};
	/** None while it is measured: on one line (unwrapped) first, then, wrapped, whether it fits MaxTitleLines. */
	ETitleLayout TitleLayout = ETitleLayout::None;
	int32		 TitleMeasureStep = 0;
	int32		 TitleMeasureFrames = 0;
	float		 TitleLineWidth = 0.0f;
	float		 TitleLineHeight = 0.0f;
	float		 TitleLaidOutWidth = 0.0f;
	float		 TitleScrollTime = 0.0f;

	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> TitleScroll;

	/** The payload last shown, in a form that ignores key order and spacing. */
	FString ShownPanelKey;
	bool	bShowingPanel = false;
	FString ShownTitle;
	FString ShownMessage;
	bool	bShownProgress = false;
	float	ShownFraction = -1.0f;

	/**
	 * The buttons, in order, with the JSON (in key form) each was made from and its label's own width --
	 * 0 until Slate has sized the label once, which is the frame after the button is added: a new button
	 * is hidden until its label has its width and the rows are chosen again, so that it is not seen in a
	 * row it then leaves. The buttons already up stay visible meanwhile.
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UUserWidget>> Buttons;
	TArray<FString> ButtonKeys;
	TArray<float>	LabelWidths;
	int32			MeasureFrames = 0;
	float			LabelScale = -1.0f;

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> ButtonRows;
	TArray<int32>			 RowSizes;
	float					 LaidOutWidth = 0.0f;

	/** When the panel last ticked: a widget ticks only while it is drawn. */
	double LastTickSeconds = -1.0;

	int32 ButtonsCreated = 0;
	int32 TextUpdates = 0;
};
