// RammsSettingsControls.cpp

#include "UI/RammsSettingsControls.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/Slider.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "RammsSettingsTheme.h"

using namespace RammsSettingsTheme;

namespace RammsSettingsControls
{
	static UButton* MakeBareButton(UWidgetTree* Tree, const FButtonStyle& Style)
	{
		UButton* Button = Tree->ConstructWidget<UButton>(UButton::StaticClass());
		Button->SetStyle(Style);
		// Precise: inside a scroll box a finger dragging the list must not press what it started on.
		Button->SetClickMethod(EButtonClickMethod::PreciseClick);
		Button->SetTouchMethod(EButtonTouchMethod::PreciseTap);
		return Button;
	}
} // namespace RammsSettingsControls

// ── Switch ──────────────────────────────────────────────

void URammsSettingsSwitch::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	Button = RammsSettingsControls::MakeBareButton(WidgetTree, FlatButton(FLinearColor::Transparent, FLinearColor::Transparent, FLinearColor::Transparent, 0.0f));
	Button->OnClicked.AddDynamic(this, &URammsSettingsSwitch::HandleClicked);
	WidgetTree->RootWidget = Button;

	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(SwitchWidth);
	Box->SetHeightOverride(SwitchHeight);
	Button->SetContent(Box);

	UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	Box->SetContent(Layers);

	Track = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Track->SetBrush(RoundedBrush(FLinearColor::White, SwitchHeight * 0.5f));
	if (UOverlaySlot* TrackSlot = Layers->AddChildToOverlay(Track))
	{
		TrackSlot->SetHorizontalAlignment(HAlign_Fill);
		TrackSlot->SetVerticalAlignment(VAlign_Fill);
	}

	Knob = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Knob->SetWidthOverride(SwitchKnob);
	Knob->SetHeightOverride(SwitchKnob);
	UBorder* KnobFill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	KnobFill->SetBrush(RoundedBrush(FLinearColor::White, SwitchKnob * 0.5f));
	Knob->SetContent(KnobFill);
	if (UOverlaySlot* KnobSlot = Layers->AddChildToOverlay(Knob))
	{
		const float Inset = (SwitchHeight - SwitchKnob) * 0.5f;
		KnobSlot->SetHorizontalAlignment(HAlign_Left);
		KnobSlot->SetVerticalAlignment(VAlign_Center);
		KnobSlot->SetPadding(FMargin(Inset, 0.0f));
	}
	ApplyPosition();
}

void URammsSettingsSwitch::SetIsOn(bool bOn, bool bInstant)
{
	bIsOn = bOn;
	if (bInstant)
	{
		Position = bOn ? 1.0f : 0.0f;
		ApplyPosition();
	}
}

void URammsSettingsSwitch::HandleClicked()
{
	SetIsOn(!bIsOn);
	OnChanged.Broadcast(bIsOn);
}

void URammsSettingsSwitch::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	const float Target = bIsOn ? 1.0f : 0.0f;
	if (Position != Target)
	{
		const float Step = InDeltaTime / AnimSeconds;
		Position = Target > Position ? FMath::Min(Target, Position + Step) : FMath::Max(Target, Position - Step);
		ApplyPosition();
	}
}

void URammsSettingsSwitch::ApplyPosition()
{
	// Smoothstep: eases at both ends, so the knob settles whichever way it is going.
	const float P = FMath::Clamp(Position, 0.0f, 1.0f);
	const float Eased = P * P * (3.0f - 2.0f * P);
	if (Track)
	{
		Track->SetBrushColor(FMath::Lerp(ControlTrack(), Accent(), Eased));
	}
	if (Knob)
	{
		const float Travel = SwitchWidth - SwitchHeight;
		Knob->SetRenderTranslation(FVector2D(Travel * Eased, 0.0f));
	}
}

// ── Segmented ───────────────────────────────────────────

void URammsSettingsSegmentClick::HandleClicked()
{
	if (URammsSettingsSegmented* Segmented = Owner.Get())
	{
		Segmented->HandleSegment(Index);
	}
}

void URammsSettingsSegmented::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// 6 between the frame and a choice and between two choices: half of it the frame's, half each cell's.
	UBorder* Frame = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Frame->SetBrush(RoundedBrush(ControlTrack() * FLinearColor(1, 1, 1, 0.6f), ControlRadius + 6.0f));
	Frame->SetPadding(FMargin(3.0f));
	WidgetTree->RootWidget = Frame;

	// A uniform grid: the cells are equal, as the choices are peers.
	Grid = WidgetTree->ConstructWidget<UUniformGridPanel>(UUniformGridPanel::StaticClass());
	Grid->SetSlotPadding(FMargin(3.0f));
	Frame->SetContent(Grid);
}

float URammsSettingsSegmented::GetCellWidthNeeded() const
{
	if (!FSlateApplication::IsInitialized())
	{
		return 0.0f;
	}
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateFontInfo				Heaviest = Font(ControlTextSize, TEXT("SemiBold"));
	float								Widest = 0.0f;
	for (const UTextBlock* Label : Labels)
	{
		if (Label)
		{
			Widest = FMath::Max(Widest, static_cast<float>(Measure->Measure(Label->GetText(), Heaviest).X));
		}
	}
	// A margin inside the fill on each side, so the chosen pill never sits tight on its label.
	return Widest + 2.0f * 10.0f + 6.0f;
}

void URammsSettingsSegmented::ArrangeColumns(int32 InColumns)
{
	Columns = FMath::Clamp(InColumns, 1, FMath::Max(1, Buttons.Num()));
	for (int32 I = 0; I < Buttons.Num(); ++I)
	{
		if (UUniformGridSlot* Cell = Cast<UUniformGridSlot>(Buttons[I]->Slot))
		{
			Cell->SetRow(I / Columns);
			Cell->SetColumn(I % Columns);
		}
	}
}

void URammsSettingsSegmented::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The width the panel gives the control, in its own units, so the interface size is already in it.
	const float Width = MyGeometry.GetLocalSize().X;
	if (Width <= 1.0f || Buttons.Num() == 0 || FMath::IsNearlyEqual(Width, LaidOutWidth, 0.5f))
	{
		return;
	}
	LaidOutWidth = Width;
	const float Cell = GetCellWidthNeeded();
	const float Inner = Width - 6.0f; // the frame's padding
	const int32 All = Buttons.Num();
	// All side by side; else two columns (a 2 x 2 grid for four); else one.
	int32 Wanted = 1;
	if (All * Cell <= Inner)
	{
		Wanted = All;
	}
	else if (All > 2 && 2 * Cell <= Inner)
	{
		Wanted = 2;
	}
	if (Wanted != Columns)
	{
		ArrangeColumns(Wanted);
	}
}

void URammsSettingsSegmented::SetOptions(const TArray<FText>& InLabels)
{
	if (!Grid)
	{
		return;
	}
	Grid->ClearChildren();
	LaidOutWidth = -1.0f;
	Buttons.Reset();
	Labels.Reset();
	Clicks.Reset();
	for (int32 I = 0; I < InLabels.Num(); ++I)
	{
		UButton*					Segment = RammsSettingsControls::MakeBareButton(WidgetTree, FlatButton(FLinearColor::Transparent, FLinearColor::Transparent, FLinearColor::Transparent, ControlRadius));
		URammsSettingsSegmentClick* Click = NewObject<URammsSettingsSegmentClick>(this);
		Click->Index = I;
		Click->Owner = this;
		Segment->OnClicked.AddDynamic(Click, &URammsSettingsSegmentClick::HandleClicked);

		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetHeightOverride(SegmentHeight - 12.0f);
		Segment->SetContent(Box);

		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Text->SetText(InLabels[I]);
		Text->SetJustification(ETextJustify::Center);
		RammsSettingsTheme::SetCentredContent(Box, Text);

		if (UUniformGridSlot* SegmentSlot = Grid->AddChildToUniformGrid(Segment, 0, I))
		{
			SegmentSlot->SetHorizontalAlignment(HAlign_Fill);
			SegmentSlot->SetVerticalAlignment(VAlign_Fill);
		}
		Buttons.Add(Segment);
		Labels.Add(Text);
		Clicks.Add(Click);
	}
	// Side by side until the first tick knows the width.
	Columns = InLabels.Num();
	StyleSegments();
}

void URammsSettingsSegmented::SetSelectedIndex(int32 Index)
{
	SelectedIndex = Index;
	StyleSegments();
}

void URammsSettingsSegmented::HandleSegment(int32 Index)
{
	if (Index == SelectedIndex || !Buttons.IsValidIndex(Index))
	{
		return;
	}
	SetSelectedIndex(Index);
	OnSelectionChanged.Broadcast(Index);
}

void URammsSettingsSegmented::StyleSegments()
{
	const FButtonStyle Chosen = FlatButton(Accent(), AccentHover(), AccentPressed(), ControlRadius);
	const FButtonStyle Other = FlatButton(FLinearColor::Transparent, FLinearColor(1, 1, 1, 0.08f), FLinearColor(1, 1, 1, 0.14f), ControlRadius);
	for (int32 I = 0; I < Buttons.Num(); ++I)
	{
		const bool bChosen = I == SelectedIndex;
		Buttons[I]->SetStyle(bChosen ? Chosen : Other);
		Labels[I]->SetFont(Font(ControlTextSize, bChosen ? TEXT("SemiBold") : TEXT("Default")));
		Labels[I]->SetColorAndOpacity(FSlateColor(bChosen ? TextPrimary() : TextSecondary()));
	}
}

// ── Slider ──────────────────────────────────────────────

void URammsSettingsSlider::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	UHorizontalBox* Line = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	WidgetTree->RootWidget = Line;

	UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	if (UHorizontalBoxSlot* LayersSlot = Line->AddChildToHorizontalBox(Layers))
	{
		LayersSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LayersSlot->SetVerticalAlignment(VAlign_Center);
	}

	// The track and its fill, inset by half a thumb at each end: that is the span the thumb's centre
	// travels with an indented handle, so the fill always ends under the thumb.
	const FMargin Inset(SliderThumb * 0.5f, 0.0f);
	USizeBox*	  TrackBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	TrackBox->SetHeightOverride(SliderTrack);
	UBorder* TrackFill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	TrackFill->SetBrush(RoundedBrush(ControlTrack(), SliderTrack * 0.5f));
	TrackBox->SetContent(TrackFill);
	if (UOverlaySlot* TrackSlot = Layers->AddChildToOverlay(TrackBox))
	{
		TrackSlot->SetHorizontalAlignment(HAlign_Fill);
		TrackSlot->SetVerticalAlignment(VAlign_Center);
		TrackSlot->SetPadding(Inset);
	}

	USizeBox* FillBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	FillBox->SetHeightOverride(SliderTrack);
	FillRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	FillBox->SetContent(FillRow);
	UBorder* Fill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Fill->SetBrush(RoundedBrush(Accent(), SliderTrack * 0.5f));
	FillRow->AddChildToHorizontalBox(Fill);
	FillRow->AddChildToHorizontalBox(WidgetTree->ConstructWidget<USpacer>(USpacer::StaticClass()));
	if (UOverlaySlot* FillSlot = Layers->AddChildToOverlay(FillBox))
	{
		FillSlot->SetHorizontalAlignment(HAlign_Fill);
		FillSlot->SetVerticalAlignment(VAlign_Center);
		FillSlot->SetPadding(Inset);
	}

	Slider = WidgetTree->ConstructWidget<USlider>(USlider::StaticClass());
	FSliderStyle Style;
	Style.SetNormalBarImage(NoBrush());
	Style.SetHoveredBarImage(NoBrush());
	Style.SetDisabledBarImage(NoBrush());
	FSlateBrush Thumb = RoundedBrush(FLinearColor::White, SliderThumb * 0.5f);
	Thumb.ImageSize = FVector2D(SliderThumb, SliderThumb);
	FSlateBrush ThumbHover = Thumb;
	ThumbHover.TintColor = FSlateColor(SRGB(230, 236, 250));
	Style.SetNormalThumbImage(Thumb);
	Style.SetHoveredThumbImage(ThumbHover);
	Style.SetDisabledThumbImage(Thumb);
	Style.SetBarThickness(SliderTrack);
	Slider->SetWidgetStyle(Style);
	Slider->SetIndentHandle(true);
	Slider->SetStepSize(1.0f);
	// Steps for a drag too, not only for keys: the thumb lands on a value, and the fill under it.
	// Set by name: USlider exposes MouseUsesStep to the editor but not as a C++ setter in this engine.
	if (FBoolProperty* MouseUsesStep = FindFProperty<FBoolProperty>(USlider::StaticClass(), TEXT("MouseUsesStep")))
	{
		MouseUsesStep->SetPropertyValue_InContainer(Slider, true);
	}
	Slider->OnValueChanged.AddDynamic(this, &URammsSettingsSlider::HandleValueChanged);
	Slider->OnMouseCaptureBegin.AddDynamic(this, &URammsSettingsSlider::HandleCaptureBegin);
	Slider->OnMouseCaptureEnd.AddDynamic(this, &URammsSettingsSlider::HandleCaptureEnd);
	Slider->OnControllerCaptureBegin.AddDynamic(this, &URammsSettingsSlider::HandleControllerCaptureBegin);
	Slider->OnControllerCaptureEnd.AddDynamic(this, &URammsSettingsSlider::HandleCaptureEnd);
	USizeBox* SliderBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	// Taller than the thumb, so the whole strip takes a finger, not only the thumb.
	SliderBox->SetHeightOverride(SliderThumb + 24.0f);
	SliderBox->SetContent(Slider);
	if (UOverlaySlot* SliderSlot = Layers->AddChildToOverlay(SliderBox))
	{
		SliderSlot->SetHorizontalAlignment(HAlign_Fill);
		SliderSlot->SetVerticalAlignment(VAlign_Center);
	}

	ValueBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	ValueBox->SetMinDesiredWidth(150.0f);
	ValueText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	ValueText->SetFont(Font(ValueTextSize, TEXT("Medium")));
	ValueText->SetColorAndOpacity(FSlateColor(TextPrimary()));
	ValueText->SetJustification(ETextJustify::Right);
	ValueBox->SetContent(ValueText);
	if (UHorizontalBoxSlot* ValueSlot = Line->AddChildToHorizontalBox(ValueBox))
	{
		ValueSlot->SetVerticalAlignment(VAlign_Center);
		ValueSlot->SetPadding(FMargin(20.0f, 0.0f, 4.0f, 0.0f));
	}
}

void URammsSettingsSlider::SetValueMinWidth(float Width)
{
	if (ValueBox)
	{
		ValueBox->SetMinDesiredWidth(Width);
	}
}

void URammsSettingsSlider::SetSwatch(TFunction<FLinearColor(float)> InColour)
{
	SwatchColour = MoveTemp(InColour);
	UHorizontalBox* Line = Cast<UHorizontalBox>(WidgetTree ? WidgetTree->RootWidget : nullptr);
	if (!Swatch && Line)
	{
		constexpr float Size = 34.0f;
		USizeBox*		Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetWidthOverride(Size);
		Box->SetHeightOverride(Size);
		Swatch = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
		// A ring round it so a colour close to the card's still shows as a dot.
		FSlateBrush Dot = RoundedBrush(FLinearColor::White, Size * 0.5f);
		Dot.OutlineSettings.Color = FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.55f));
		Dot.OutlineSettings.Width = 2.0f;
		Swatch->SetBrush(Dot);
		Box->SetContent(Swatch);
		// Between the track and the value.
		if (UHorizontalBoxSlot* DotSlot = Cast<UHorizontalBoxSlot>(Line->InsertChildAt(1, Box)))
		{
			DotSlot->SetVerticalAlignment(VAlign_Center);
			DotSlot->SetPadding(FMargin(20.0f, 0.0f, 0.0f, 0.0f));
		}
	}
	ShowIndex(ShownIndex);
}

void URammsSettingsSlider::Setup(const TArray<float>& InValues, TFunction<FText(float)> InFormat)
{
	Values = InValues;
	Format = MoveTemp(InFormat);
	if (Slider)
	{
		Slider->SetMinValue(0.0f);
		Slider->SetMaxValue(FMath::Max(1, Values.Num() - 1));
		Slider->SetStepSize(1.0f);
	}
	ShowIndex(FMath::Clamp(ShownIndex, 0, FMath::Max(0, Values.Num() - 1)));
}

void URammsSettingsSlider::SetValue(float Value)
{
	int32 Best = 0;
	float BestDistance = TNumericLimits<float>::Max();
	for (int32 I = 0; I < Values.Num(); ++I)
	{
		// A negative value ("always") matches only itself.
		const float Distance = (Values[I] < 0.0f) != (Value < 0.0f) ? TNumericLimits<float>::Max() : FMath::Abs(Values[I] - Value);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = I;
		}
	}
	CommittedIndex = Best;
	if (Slider)
	{
		Slider->SetValue(static_cast<float>(Best));
	}
	ShowIndex(Best);
}

float URammsSettingsSlider::GetValue() const
{
	return Values.IsValidIndex(ShownIndex) ? Values[ShownIndex] : 0.0f;
}

void URammsSettingsSlider::SimulateCommitIndex(int32 Index)
{
	if (Slider)
	{
		Slider->SetValue(static_cast<float>(Index));
	}
	ShowIndex(Index);
	Commit();
}

void URammsSettingsSlider::HandleValueChanged(float SliderValue)
{
	ShowIndex(FMath::RoundToInt(SliderValue));
	if (!bCapturing)
	{
		// Changed without a capture (a key, or a touch drag on a platform that does not capture): no
		// capture end will come to say the change is over, so commit once it has rested a moment.
		PendingCommitSeconds = 0.35f;
	}
}

void URammsSettingsSlider::HandleCaptureBegin()
{
	bCapturing = true;
	bPointerCapture = true;
	PendingCommitSeconds = -1.0f;
}

void URammsSettingsSlider::HandleControllerCaptureBegin()
{
	bCapturing = true;
	bPointerCapture = false;
	PendingCommitSeconds = -1.0f;
}

void URammsSettingsSlider::HandleCaptureEnd()
{
	bCapturing = false;
	bPointerCapture = false;
	PendingCommitSeconds = -1.0f;
	// Onto the step it shows, even when that step was already committed (released where it started).
	if (Slider)
	{
		Slider->SetValue(static_cast<float>(ShownIndex));
	}
	Commit();
}

void URammsSettingsSlider::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// A pointer capture lost without its end event (the window losing focus mid-drag) still ends
	// the drag, or the slider would wait for an end that never comes.
	// A short grace, so a drag whose capture is taken a frame after its begin event is not ended.
	if (bCapturing && bPointerCapture && Slider && !Slider->HasMouseCapture())
	{
		CaptureMissingSeconds += InDeltaTime;
		if (CaptureMissingSeconds > 0.25f)
		{
			HandleCaptureEnd();
		}
	}
	else
	{
		CaptureMissingSeconds = 0.0f;
	}
	if (PendingCommitSeconds >= 0.0f && !bCapturing)
	{
		PendingCommitSeconds -= InDeltaTime;
		if (PendingCommitSeconds < 0.0f)
		{
			Commit();
		}
	}
}

void URammsSettingsSlider::ShowIndex(int32 Index)
{
	if (Values.IsEmpty())
	{
		return;
	}
	ShownIndex = FMath::Clamp(Index, 0, Values.Num() - 1);
	if (ValueText)
	{
		ValueText->SetText(Format ? Format(Values[ShownIndex]) : FText::AsNumber(Values[ShownIndex]));
	}
	if (Swatch && SwatchColour)
	{
		Swatch->SetBrushColor(SwatchColour(Values[ShownIndex]));
	}
	if (FillRow && FillRow->GetChildrenCount() == 2)
	{
		const float Fraction = Values.Num() > 1 ? static_cast<float>(ShownIndex) / (Values.Num() - 1) : 1.0f;
		if (UHorizontalBoxSlot* FillSlot = Cast<UHorizontalBoxSlot>(FillRow->GetChildAt(0)->Slot))
		{
			FillSlot->SetSize(RammsSettingsTheme::Weight(Fraction));
		}
		if (UHorizontalBoxSlot* RestSlot = Cast<UHorizontalBoxSlot>(FillRow->GetChildAt(1)->Slot))
		{
			RestSlot->SetSize(RammsSettingsTheme::Weight(1.0f - Fraction));
		}
	}
}

void URammsSettingsSlider::Commit()
{
	if (ShownIndex == CommittedIndex || !Values.IsValidIndex(ShownIndex))
	{
		return;
	}
	CommittedIndex = ShownIndex;
	OnCommitted.Broadcast(Values[ShownIndex]);
}
