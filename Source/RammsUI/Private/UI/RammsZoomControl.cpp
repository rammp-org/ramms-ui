// RammsZoomControl.cpp

#include "UI/RammsZoomControl.h"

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
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "RammsCameraZoom.h"
#include "RammsSettingsTheme.h"
#include "UI/RammsInteractionPanelBase.h"
#include "UI/RammsSettingsButton.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "RammsZoomControl"

using namespace RammsSettingsTheme;

namespace RammsZoomControlPrivate
{
	// Slate units, which the viewport's DPI scale (about 0.67 on a 720 px wide portrait screen) and
	// the operator's interface size multiply: big targets, for whoever cannot pinch.
	constexpr float ButtonSize = 112.0f;
	constexpr float StepButtonSize = 84.0f;
	constexpr float SliderLength = 440.0f;
	constexpr float SliderWidth = 96.0f;
	constexpr float Thumb = 56.0f;
	constexpr float Track = 12.0f;
	constexpr float MinSliderLength = 140.0f;
	/** Shorter than this there is no slider: + and - still zoom, a step at a time. */
	constexpr float MinUsableSlider = 60.0f;
	constexpr float EdgeMargin = 36.0f;
	constexpr float BottomMargin = 56.0f;
	constexpr float Gap = 18.0f;
	/** Room kept free at the top for the HUD's top bar where it cannot be measured (no settings gear in it). */
	constexpr float TopReserve = 160.0f;
	/** The card's height without the slider: its padding, the + and - buttons, Reset, and spacing. */
	constexpr float CardFixed = 18.0f * 2.0f + StepButtonSize * 2.0f + 20.0f + 16.0f + 60.0f;

	/** The button's fill: the top bar's navy, a little see-through over the scene. */
	inline FLinearColor ButtonFill()
	{
		return FLinearColor(0.026973f, 0.040616f, 0.098958f, 0.88f);
	}
	inline FLinearColor ButtonHover()
	{
		return FLinearColor(0.05f, 0.07f, 0.15f, 0.92f);
	}
	inline FLinearColor ButtonPressed()
	{
		return FLinearColor(0.08f, 0.11f, 0.22f, 0.95f);
	}

	/** A white bar, rounded at its ends. */
	inline UWidget* Bar(UWidgetTree* Tree, float Width, float Height)
	{
		USizeBox* Box = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetWidthOverride(Width);
		Box->SetHeightOverride(Height);
		UBorder* Fill = Tree->ConstructWidget<UBorder>(UBorder::StaticClass());
		Fill->SetBrush(RoundedBrush(FLinearColor::White, FMath::Min(Width, Height) * 0.5f));
		Fill->SetVisibility(ESlateVisibility::HitTestInvisible);
		Box->SetContent(Fill);
		Box->SetVisibility(ESlateVisibility::HitTestInvisible);
		return Box;
	}

	/** Put Child in Overlay at (X, Y) from its top left. */
	inline void Place(UOverlay* Overlay, UWidget* Child, float X, float Y)
	{
		if (UOverlaySlot* ChildSlot = Overlay->AddChildToOverlay(Child))
		{
			ChildSlot->SetHorizontalAlignment(HAlign_Left);
			ChildSlot->SetVerticalAlignment(VAlign_Top);
			ChildSlot->SetPadding(FMargin(X, Y, 0.0f, 0.0f));
		}
	}
} // namespace RammsZoomControlPrivate

using namespace RammsZoomControlPrivate;

/** Tells the zoom control about every press (a touch's too: Slate routes touch starts through here). */
class FRammsZoomOutsidePressWatcher : public IInputProcessor
{
public:
	explicit FRammsZoomOutsidePressWatcher(URammsZoomControl* InControl)
		: Control(InControl)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		if (URammsZoomControl* C = Control.Get())
		{
			C->HandlePressAnywhere(MouseEvent.GetScreenSpacePosition());
		}
		return false;
	}

	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		return HandleMouseButtonDownEvent(SlateApp, MouseEvent);
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("RammsZoomOutsidePressWatcher"); }

private:
	TWeakObjectPtr<URammsZoomControl> Control;
};

void URammsZoomControl::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// Only the button and the card take presses; the rest of the screen is the HUD's and the scene's.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ZoomRoot"));
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Root;

	// Both containers sit at the bottom right; the card and the button live in one of them at a time.
	Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ZoomColumn"));
	Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ZoomRow"));
	for (UPanelWidget* Container : { static_cast<UPanelWidget*>(Column), static_cast<UPanelWidget*>(Row) })
	{
		Container->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* ContainerSlot = Root->AddChildToOverlay(Container))
		{
			ContainerSlot->SetHorizontalAlignment(HAlign_Right);
			ContainerSlot->SetVerticalAlignment(VAlign_Bottom);
			ContainerSlot->SetPadding(FMargin(0.0f, 0.0f, EdgeMargin, BottomMargin));
		}
	}
	BottomOffset = BottomMargin;
	TopLimit = TopReserve;

	// ── The slider card, over the button: + at the top (in), - at the bottom (out), Reset under it.
	UBorder* Card = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ZoomSliderCard"));
	Card->SetBrush(CardBrush());
	Card->SetPadding(FMargin(14.0f, 18.0f));
	Card->SetVisibility(ESlateVisibility::Collapsed);
	SliderCard = Card;
	UVerticalBox* CardColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Card->SetContent(CardColumn);

	UButton* ZoomIn = MakeRoundButton(TEXT("ZoomInButton"), StepButtonSize, MakeGlyph(true, 34.0f));
	ZoomIn->OnClicked.AddDynamic(this, &URammsZoomControl::HandleZoomInClicked);
	if (UVerticalBoxSlot* InSlot = CardColumn->AddChildToVerticalBox(ZoomIn))
	{
		InSlot->SetHorizontalAlignment(HAlign_Center);
	}

	SliderBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	SliderBox->SetWidthOverride(SliderWidth);
	SliderBox->SetHeightOverride(SliderLength);
	Slider = WidgetTree->ConstructWidget<USlider>(USlider::StaticClass(), TEXT("ZoomSlider"));
	{
		FSliderStyle Style;
		FSlateBrush TrackBrush = RoundedBrush(ControlTrack(), Track * 0.5f);
		Style.SetNormalBarImage(TrackBrush);
		Style.SetHoveredBarImage(TrackBrush);
		Style.SetDisabledBarImage(TrackBrush);
		FSlateBrush ThumbBrush = RoundedBrush(FLinearColor::White, Thumb * 0.5f);
		ThumbBrush.ImageSize = FVector2D(Thumb, Thumb);
		FSlateBrush ThumbHover = ThumbBrush;
		ThumbHover.TintColor = FSlateColor(SRGB(230, 236, 250));
		Style.SetNormalThumbImage(ThumbBrush);
		Style.SetHoveredThumbImage(ThumbHover);
		Style.SetDisabledThumbImage(ThumbBrush);
		Style.SetBarThickness(Track);
		Slider->SetWidgetStyle(Style);
	}
	Slider->SetOrientation(Orient_Vertical);
	Slider->SetMinValue(0.0f);
	Slider->SetMaxValue(1.0f);
	Slider->SetIndentHandle(true);
	Slider->OnValueChanged.AddDynamic(this, &URammsZoomControl::HandleSliderChanged);
	Slider->OnMouseCaptureBegin.AddDynamic(this, &URammsZoomControl::HandleSliderCaptureBegin);
	Slider->OnMouseCaptureEnd.AddDynamic(this, &URammsZoomControl::HandleSliderCaptureEnd);
	SliderBox->SetContent(Slider);
	if (UVerticalBoxSlot* SliderSlot = CardColumn->AddChildToVerticalBox(SliderBox))
	{
		SliderSlot->SetHorizontalAlignment(HAlign_Center);
		SliderSlot->SetPadding(FMargin(0.0f, 10.0f));
	}

	UButton* ZoomOut = MakeRoundButton(TEXT("ZoomOutButton"), StepButtonSize, MakeGlyph(false, 34.0f));
	ZoomOut->OnClicked.AddDynamic(this, &URammsZoomControl::HandleZoomOutClicked);
	if (UVerticalBoxSlot* OutSlot = CardColumn->AddChildToVerticalBox(ZoomOut))
	{
		OutSlot->SetHorizontalAlignment(HAlign_Center);
	}

	UButton* Reset = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("ZoomResetButton"));
	Reset->SetStyle(FlatButton(FLinearColor(1, 1, 1, 0.08f), FLinearColor(1, 1, 1, 0.14f), FLinearColor(1, 1, 1, 0.2f), 24.0f));
	Reset->SetClickMethod(EButtonClickMethod::DownAndUp);
	Reset->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	{
		USizeBox* ResetBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		ResetBox->SetHeightOverride(60.0f);
		ResetBox->SetMinDesiredWidth(StepButtonSize + 28.0f);
		UTextBlock* ResetText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		ResetText->SetText(LOCTEXT("Reset", "Reset"));
		ResetText->SetFont(Font(ControlTextSize - 2.0f, TEXT("Medium")));
		ResetText->SetColorAndOpacity(FSlateColor(TextPrimary()));
		SetCentredContent(ResetBox, ResetText);
		if (USizeBoxSlot* TextSlot = Cast<USizeBoxSlot>(ResetText->Slot))
		{
			TextSlot->SetPadding(FMargin(16.0f, 0.0f));
		}
		Reset->SetContent(ResetBox);
	}
	Reset->OnClicked.AddDynamic(this, &URammsZoomControl::HandleResetClicked);
	if (UVerticalBoxSlot* ResetSlot = CardColumn->AddChildToVerticalBox(Reset))
	{
		ResetSlot->SetHorizontalAlignment(HAlign_Center);
		ResetSlot->SetPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f));
	}

	// ── The button: a magnifier, white like the top bar's gear.
	Button = MakeRoundButton(TEXT("ZoomButton"), ButtonSize, MakeMagnifier());
	Button->OnClicked.AddDynamic(this, &URammsZoomControl::HandleButtonClicked);
	PlaceIn(Column, Card, FMargin(0.0f, 0.0f, 0.0f, Gap));
	PlaceIn(Column, Button, FMargin(0.0f));
	UpdateButtonLook();
}

void URammsZoomControl::NativeConstruct()
{
	Super::NativeConstruct();
	if (!PressWatcher.IsValid() && FSlateApplication::IsInitialized() && !IsDesignTime())
	{
		PressWatcher = MakeShared<FRammsZoomOutsidePressWatcher>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(PressWatcher);
	}
}

void URammsZoomControl::NativeDestruct()
{
	if (PressWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(PressWatcher);
	}
	PressWatcher.Reset();
	Super::NativeDestruct();
}

void URammsZoomControl::HandlePressAnywhere(const FVector2D& ScreenPosition)
{
	if (!bSliderOpen)
	{
		return;
	}
	// On the card, or the button (which toggles it itself): the slider stays.
	for (const UWidget* Inside : { static_cast<const UWidget*>(SliderCard.Get()), static_cast<const UWidget*>(Button.Get()) })
	{
		if (Inside && Inside->GetCachedWidget().IsValid() && Inside->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return;
		}
	}
	SetSliderOpen(false);
}

void URammsZoomControl::PlaceIn(UPanelWidget* Parent, UWidget* Child, const FMargin& ChildPadding)
{
	Child->RemoveFromParent();
	if (UVerticalBox* AsColumn = Cast<UVerticalBox>(Parent))
	{
		if (UVerticalBoxSlot* ChildSlot = AsColumn->AddChildToVerticalBox(Child))
		{
			ChildSlot->SetHorizontalAlignment(HAlign_Center);
			ChildSlot->SetPadding(ChildPadding);
		}
	}
	else if (UHorizontalBox* AsRow = Cast<UHorizontalBox>(Parent))
	{
		if (UHorizontalBoxSlot* ChildSlot = AsRow->AddChildToHorizontalBox(Child))
		{
			ChildSlot->SetVerticalAlignment(VAlign_Bottom);
			ChildSlot->SetPadding(ChildPadding);
		}
	}
}

void URammsZoomControl::FindNeighbours()
{
	UWorld* World = GetWorld();
	Panels.Reset();
	for (TObjectIterator<URammsInteractionPanelBase> It; It; ++It)
	{
		if (!It->IsTemplate() && It->GetWorld() == World)
		{
			Panels.Add(*It);
		}
	}
	TopBar = nullptr;
	for (TObjectIterator<URammsSettingsButton> It; It; ++It)
	{
		if (!It->IsTemplate() && It->GetWorld() == World)
		{
			TopBar = *It;
			break;
		}
	}
}

float URammsZoomControl::MeasureTopLimit(const FGeometry& MyGeometry) const
{
	// The settings gear fills the top bar's height: under it is where the bar ends.
	if (const UWidget* Gear = TopBar.Get())
	{
		if (Gear->IsVisible() && Gear->GetCachedWidget().IsValid())
		{
			const FSlateRect Rect = Gear->GetTickSpaceGeometry().GetRenderBoundingRect();
			const float		 BarBottom = static_cast<float>(MyGeometry.AbsoluteToLocal(Rect.GetBottomRight()).Y);
			if (BarBottom > 0.0f && BarBottom < MyGeometry.GetLocalSize().Y * 0.5f)
			{
				return BarBottom + Gap;
			}
		}
	}
	return TopReserve;
}

void URammsZoomControl::PlaceClearOfPanels(const FGeometry& MyGeometry)
{
	const FVector2D Size = MyGeometry.GetLocalSize();
	float			Bottom = BottomMargin;
	// Where the button is when nothing is in its way.
	const float ButtonLeft = static_cast<float>(Size.X) - EdgeMargin - ButtonSize;
	const float ButtonRight = static_cast<float>(Size.X) - EdgeMargin;
	const float ButtonTop = static_cast<float>(Size.Y) - BottomMargin - ButtonSize;
	const float ButtonBottom = static_cast<float>(Size.Y) - BottomMargin;
	for (const TWeakObjectPtr<URammsInteractionPanelBase>& Weak : Panels)
	{
		const URammsInteractionPanelBase* Panel = Weak.Get();
		if (!Panel || !Panel->IsShowing())
		{
			continue;
		}
		// Where it is drawn, its entrance animation included.
		const FSlateRect Rect = Panel->GetTickSpaceGeometry().GetRenderBoundingRect();
		const FVector2D	 TopLeft = MyGeometry.AbsoluteToLocal(Rect.GetTopLeft());
		const FVector2D	 BottomRight = MyGeometry.AbsoluteToLocal(Rect.GetBottomRight());
		if (TopLeft.X >= ButtonRight || BottomRight.X <= ButtonLeft || TopLeft.Y >= ButtonBottom || BottomRight.Y <= ButtonTop)
		{
			continue; // not where the button would be
		}
		// Above the panel, and no higher than under the top bar: a panel taller than that is covered at
		// its top edge, which is its title, and not at its buttons.
		const float Above = static_cast<float>(Size.Y - TopLeft.Y) + Gap;
		Bottom = FMath::Max(Bottom, FMath::Min(Above, static_cast<float>(Size.Y) - TopLimit - ButtonSize));
	}
	// Moved there by Relayout, which runs when it changes.
	BottomOffset = Bottom;
}

void URammsZoomControl::Relayout(float Height)
{
	LaidOutHeight = Height;
	LaidOutBottom = BottomOffset;
	LaidOutTop = TopLimit;
	// Over the button while that leaves a usable slider, else beside it, which gives the slider the
	// button's height and gap back. Between the button's bottom (risen above the engine panel, if it
	// is up) and the top bar.
	const float Room = Height - BottomOffset - TopLimit;
	float		Free = Room - CardFixed;
	const float OverLength = Free - ButtonSize - Gap;
	const bool	bWantSide = OverLength < MinSliderLength * 2.0f && Free > OverLength;
	// Beside the button, with no room above it for a usable slider (the button risen above a panel
	// in landscape), the card reaches down past the button instead: over the engine panel, which it
	// leaves again when it closes (it opens only when asked for, and closes with a tap anywhere else).
	CardDrop = 0.0f;
	if (bWantSide && Free < MinSliderLength)
	{
		CardDrop = FMath::Clamp(MinSliderLength - Free, 0.0f, FMath::Max(BottomOffset - Gap, 0.0f));
		Free += CardDrop;
	}
	// As long as there is room for and no longer, so the card never reaches over the top bar or off
	// the screen; with no room for a usable slider, none: + and - still zoom.
	const float Length = FMath::Min(bWantSide ? Free : OverLength, SliderLength);
	ShownSliderLength = Length >= MinUsableSlider ? Length : 0.0f;
	if (SliderBox)
	{
		SliderBox->SetHeightOverride(FMath::Max(ShownSliderLength, 1.0f));
		SliderBox->SetVisibility(ShownSliderLength > 0.0f ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	// Not even room for + and - and Reset (a short screen at a large interface size): the card is
	// drawn smaller, from its bottom, to stay under the top bar.
	if (SliderCard)
	{
		const float CardRoom = bWantSide ? Room + CardDrop : Room - ButtonSize - Gap;
		const float CardHeight = CardFixed + ShownSliderLength;
		const float Scale = CardRoom < CardHeight ? FMath::Max(CardRoom, 1.0f) / CardHeight : 1.0f;
		SliderCard->SetRenderTransformPivot(FVector2D(0.5f, 1.0f));
		SliderCard->SetRenderScale(FVector2D(Scale, Scale));
	}

	if (bWantSide != bSide || !SliderCard || !SliderCard->GetParent())
	{
		bSide = bWantSide;
		if (bSide)
		{
			PlaceIn(Row, SliderCard, FMargin(0.0f, 0.0f, Gap, 0.0f));
			PlaceIn(Row, Button, FMargin(0.0f));
		}
		else
		{
			PlaceIn(Column, SliderCard, FMargin(0.0f, 0.0f, 0.0f, Gap));
			PlaceIn(Column, Button, FMargin(0.0f));
		}
		const ESlateVisibility Shown = bButtonShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		Column->SetVisibility(bSide ? ESlateVisibility::Collapsed : Shown);
		Row->SetVisibility(bSide ? Shown : ESlateVisibility::Collapsed);
	}

	// The button as high as PlaceClearOfPanels put it; in the row, the card's bottom CardDrop below the
	// button's.
	if (UOverlaySlot* ColumnSlot = Column ? Cast<UOverlaySlot>(Column->Slot) : nullptr)
	{
		ColumnSlot->SetPadding(FMargin(0.0f, 0.0f, EdgeMargin, BottomOffset));
	}
	if (UOverlaySlot* RowSlot = Row ? Cast<UOverlaySlot>(Row->Slot) : nullptr)
	{
		RowSlot->SetPadding(FMargin(0.0f, 0.0f, EdgeMargin, BottomOffset - CardDrop));
	}
	if (UHorizontalBoxSlot* ButtonSlot = bSide && Button ? Cast<UHorizontalBoxSlot>(Button->Slot) : nullptr)
	{
		ButtonSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, CardDrop));
	}
}

UButton* URammsZoomControl::MakeRoundButton(FName Name, float Size, UWidget* Content)
{
	UButton* Round = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
	Round->SetStyle(FlatButton(ButtonFill(), ButtonHover(), ButtonPressed(), Size * 0.5f));
	// Pressed when the finger lands and clicked when it lifts over the button, as the top bar's gear:
	// a "precise tap" would be cancelled by a finger's few pixels of drift.
	Round->SetClickMethod(EButtonClickMethod::DownAndUp);
	Round->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Size);
	Box->SetHeightOverride(Size);
	SetCentredContent(Box, Content);
	Round->SetContent(Box);
	return Round;
}

UWidget* URammsZoomControl::MakeMagnifier()
{
	// A lens ring with a + in it and a handle to the lower right, from rounded boxes: no icon asset.
	constexpr float Size = 62.0f;
	constexpr float Lens = 42.0f;
	constexpr float Stroke = 6.0f;
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Size);
	Box->SetHeightOverride(Size);
	Box->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlay* Parts = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	Box->SetContent(Parts);

	USizeBox* RingBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	RingBox->SetWidthOverride(Lens);
	RingBox->SetHeightOverride(Lens);
	UBorder* Ring = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	FSlateBrush RingBrush;
	RingBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	RingBrush.TintColor = FSlateColor(FLinearColor::Transparent);
	RingBrush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(Lens * 0.5f, Lens * 0.5f, Lens * 0.5f, Lens * 0.5f), FSlateColor(FLinearColor::White), Stroke);
	RingBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Ring->SetBrush(RingBrush);
	RingBox->SetContent(Ring);
	Place(Parts, RingBox, 0.0f, 0.0f);

	// The + in the lens.
	const float PlusLength = Lens * 0.42f;
	const float PlusStroke = Stroke - 1.0f;
	Place(Parts, Bar(WidgetTree, PlusLength, PlusStroke), (Lens - PlusLength) * 0.5f, (Lens - PlusStroke) * 0.5f);
	Place(Parts, Bar(WidgetTree, PlusStroke, PlusLength), (Lens - PlusStroke) * 0.5f, (Lens - PlusLength) * 0.5f);

	// The handle: a bar from the ring's lower right edge outwards, turned 45 degrees.
	const float HandleLength = 24.0f;
	const float HandleStroke = Stroke + 1.0f;
	const float Centre = Lens * 0.5f + (Lens * 0.5f + HandleLength * 0.5f - 2.0f) * 0.7071f;
	UWidget*	Handle = Bar(WidgetTree, HandleStroke, HandleLength);
	Handle->SetRenderTransformAngle(-45.0f);
	Place(Parts, Handle, Centre - HandleStroke * 0.5f, Centre - HandleLength * 0.5f);
	return Box;
}

UWidget* URammsZoomControl::MakeGlyph(bool bPlus, float Size)
{
	constexpr float Stroke = 6.0f;
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Size);
	Box->SetHeightOverride(Size);
	Box->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlay* Parts = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	Box->SetContent(Parts);
	Place(Parts, Bar(WidgetTree, Size, Stroke), 0.0f, (Size - Stroke) * 0.5f);
	if (bPlus)
	{
		Place(Parts, Bar(WidgetTree, Stroke, Size), (Size - Stroke) * 0.5f, 0.0f);
	}
	return Box;
}

void URammsZoomControl::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);

	// The panels and the top bar come and go with the HUD: looked for again every second.
	FindAgainIn -= InDeltaTime;
	if (FindAgainIn <= 0.0f)
	{
		FindNeighbours();
		FindAgainIn = 1.0f;
	}
	TopLimit = MeasureTopLimit(MyGeometry);
	PlaceClearOfPanels(MyGeometry);

	const float Height = static_cast<float>(MyGeometry.GetLocalSize().Y);
	if (Height > 0.0f
		&& (!FMath::IsNearlyEqual(Height, LaidOutHeight, 1.0f) || !FMath::IsNearlyEqual(BottomOffset, LaidOutBottom, 0.5f)
			|| !FMath::IsNearlyEqual(TopLimit, LaidOutTop, 1.0f)))
	{
		Relayout(Height);
	}

	// Only while there is a camera to zoom: another view target (a fixed camera, say) may not zoom.
	const bool bCanZoom = URammsCameraZoomLibrary::CanZoom(this);
	if (bCanZoom != bButtonShown)
	{
		bButtonShown = bCanZoom;
		UPanelWidget* InUse = bSide ? static_cast<UPanelWidget*>(Row) : static_cast<UPanelWidget*>(Column);
		if (InUse)
		{
			InUse->SetVisibility(bCanZoom ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
		if (!bCanZoom)
		{
			SetSliderOpen(false);
		}
	}
	// Follow the camera, so a pinch or a double-tap drag moves the slider too.
	if (bSliderOpen && !bDragging)
	{
		SyncFromCamera();
	}
}

void URammsZoomControl::SetSliderOpen(bool bOpen)
{
	bSliderOpen = bOpen && bButtonShown;
	if (SliderCard)
	{
		SliderCard->SetVisibility(bSliderOpen ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (bSliderOpen)
	{
		SyncFromCamera();
	}
	UpdateButtonLook();
}

float URammsZoomControl::GetSliderValue() const
{
	return Slider ? Slider->GetValue() : 0.0f;
}

void URammsZoomControl::SimulateSliderValue(float Value)
{
	if (Slider)
	{
		Slider->SetValue(FMath::Clamp(Value, 0.0f, 1.0f));
		HandleSliderChanged(Slider->GetValue());
	}
}

void URammsZoomControl::SyncFromCamera()
{
	float Zoom = 0.0f;
	if (Slider && URammsCameraZoomLibrary::GetZoom(this, Zoom) && !FMath::IsNearlyEqual(Slider->GetValue(), Zoom, 0.001f))
	{
		TGuardValue<bool> Guard(bSyncing, true);
		Slider->SetValue(Zoom);
	}
}

void URammsZoomControl::UpdateButtonLook()
{
	if (Button)
	{
		// The accent while the slider is open, as a toggled button.
		Button->SetStyle(bSliderOpen ? FlatButton(Accent(), AccentHover(), AccentPressed(), ButtonSize * 0.5f)
									 : FlatButton(ButtonFill(), ButtonHover(), ButtonPressed(), ButtonSize * 0.5f));
	}
}

void URammsZoomControl::Nudge(float Delta)
{
	float Zoom = 0.0f;
	if (URammsCameraZoomLibrary::GetZoom(this, Zoom))
	{
		URammsCameraZoomLibrary::SetZoom(this, FMath::Clamp(Zoom + Delta, 0.0f, 1.0f));
		SyncFromCamera();
	}
}

void URammsZoomControl::HandleButtonClicked()
{
	SetSliderOpen(!bSliderOpen);
}

void URammsZoomControl::HandleZoomInClicked()
{
	Nudge(ZoomStep);
}

void URammsZoomControl::HandleZoomOutClicked()
{
	Nudge(-ZoomStep);
}

void URammsZoomControl::HandleResetClicked()
{
	URammsCameraZoomLibrary::ResetZoom(this);
	SyncFromCamera();
}

void URammsZoomControl::HandleSliderChanged(float Value)
{
	if (!bSyncing)
	{
		URammsCameraZoomLibrary::SetZoom(this, Value);
	}
}

void URammsZoomControl::HandleSliderCaptureBegin()
{
	bDragging = true;
}

void URammsZoomControl::HandleSliderCaptureEnd()
{
	bDragging = false;
}

FReply URammsZoomControl::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsZoomControl::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsZoomControl::NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent)
{
	return FReply::Handled();
}

FReply URammsZoomControl::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
