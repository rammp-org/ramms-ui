// RammsViewControl.cpp

#include "UI/RammsViewControl.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "RammsSettingsTheme.h"
#include "UI/RammsHudCorner.h"

#define LOCTEXT_NAMESPACE "RammsViewControl"

namespace SettingsTheme = RammsSettingsTheme;

namespace RammsViewControlPrivate
{
	// Slate units, as the zoom button's: the viewport's DPI scale and the interface size multiply them.
	constexpr float ButtonSize = 112.0f;
	constexpr float EdgeMargin = 36.0f;
	constexpr float BottomMargin = 56.0f;
	constexpr float Gap = 18.0f;
	/** Room kept free at the top for the HUD's top bar where it cannot be measured (no settings gear in it). */
	constexpr float TopReserve = 160.0f;
	/** The picture's height: as much as there is room for up to MaxDiagram; below MinDiagram the card is drawn smaller. */
	constexpr float MaxDiagram = 640.0f;
	constexpr float MinDiagram = 300.0f;
	constexpr float CardPadding = 18.0f;
	constexpr float CaptionHeight = 52.0f;
	/** The card's height without the picture. */
	constexpr float CardFixed = CardPadding * 2.0f + CaptionHeight;
	/** A view button's size, for the picture's height (13 %), within these. */
	constexpr float MinViewButton = 60.0f;
	constexpr float MaxViewButton = 84.0f;

	/** The zoom button's fill: the top bar's navy, a little see-through over the scene. */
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

	/** A view button's size for a picture this tall. */
	inline float ViewButtonSize(float DiagramHeight)
	{
		return FMath::Clamp(DiagramHeight * 0.13f, MinViewButton, MaxViewButton);
	}
} // namespace RammsViewControlPrivate

namespace VC = RammsViewControlPrivate;

/** Tells the view control about every press (a touch's too: Slate routes touch starts through here). */
class FRammsViewOutsidePressWatcher : public IInputProcessor
{
public:
	explicit FRammsViewOutsidePressWatcher(URammsViewControl* InControl)
		: Control(InControl)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		if (URammsViewControl* C = Control.Get())
		{
			C->HandlePressAnywhere(MouseEvent.GetScreenSpacePosition());
		}
		return false;
	}

	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		return HandleMouseButtonDownEvent(SlateApp, MouseEvent);
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("RammsViewOutsidePressWatcher"); }

private:
	TWeakObjectPtr<URammsViewControl> Control;
};

void URammsViewButtonHandler::HandleClicked()
{
	if (URammsViewControl* C = Control.Get())
	{
		C->SwitchTo(Id);
	}
}

void URammsViewControl::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// Only the button and the card take presses; the rest of the screen is the HUD's and the scene's.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ViewRoot"));
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Root;

	// Both containers sit at the bottom left; the card and the button live in one of them at a time.
	Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ViewColumn"));
	Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ViewRow"));
	for (UPanelWidget* Container : { static_cast<UPanelWidget*>(Column), static_cast<UPanelWidget*>(Row) })
	{
		Container->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* ContainerSlot = Root->AddChildToOverlay(Container))
		{
			ContainerSlot->SetHorizontalAlignment(HAlign_Left);
			ContainerSlot->SetVerticalAlignment(VAlign_Bottom);
			ContainerSlot->SetPadding(FMargin(VC::EdgeMargin, 0.0f, 0.0f, VC::BottomMargin));
		}
	}
	BottomOffset = VC::BottomMargin;
	TopLimit = VC::TopReserve;

	// ── The card: the view in use, named, over the picture of the chair with a button per view.
	UBorder* CardBorder = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ViewCard"));
	CardBorder->SetBrush(SettingsTheme::CardBrush());
	CardBorder->SetPadding(FMargin(VC::CardPadding));
	CardBorder->SetVisibility(ESlateVisibility::Hidden);
	Card = CardBorder;
	UVerticalBox* CardColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	CardBorder->SetContent(CardColumn);

	USizeBox* CaptionBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	CaptionBox->SetHeightOverride(VC::CaptionHeight);
	Caption = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("ViewCaption"));
	Caption->SetText(LOCTEXT("Views", "Views"));
	Caption->SetFont(SettingsTheme::Font(SettingsTheme::ControlTextSize, TEXT("Medium")));
	Caption->SetColorAndOpacity(FSlateColor(SettingsTheme::TextPrimary()));
	Caption->SetJustification(ETextJustify::Center);
	SettingsTheme::SetCentredContent(CaptionBox, Caption);
	if (UVerticalBoxSlot* CaptionSlot = CardColumn->AddChildToVerticalBox(CaptionBox))
	{
		CaptionSlot->SetHorizontalAlignment(HAlign_Fill);
	}

	DiagramBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ViewDiagramBox"));
	DiagramLayer = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ViewDiagramLayer"));
	DiagramBox->SetContent(DiagramLayer);
	// Behind the picture (and in its place, when the views have none): a slightly lighter panel.
	UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Backdrop->SetBrush(SettingsTheme::RoundedBrush(SettingsTheme::SectionFill(), SettingsTheme::SectionRadius));
	Backdrop->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UOverlaySlot* BackdropSlot = DiagramLayer->AddChildToOverlay(Backdrop))
	{
		BackdropSlot->SetHorizontalAlignment(HAlign_Fill);
		BackdropSlot->SetVerticalAlignment(VAlign_Fill);
	}
	Diagram = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("ViewDiagram"));
	Diagram->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* DiagramSlot = DiagramLayer->AddChildToOverlay(Diagram))
	{
		DiagramSlot->SetHorizontalAlignment(HAlign_Fill);
		DiagramSlot->SetVerticalAlignment(VAlign_Fill);
	}
	if (UVerticalBoxSlot* DiagramSlot = CardColumn->AddChildToVerticalBox(DiagramBox))
	{
		DiagramSlot->SetHorizontalAlignment(HAlign_Center);
	}

	// ── The button: an eye, white like the top bar's gear.
	Button = MakeRoundButton(TEXT("ViewButton"), VC::ButtonSize, MakeEye(), VC::ButtonFill());
	Button->OnClicked.AddDynamic(this, &URammsViewControl::HandleButtonClicked);
	PlaceIn(Column, Card, FMargin(0.0f, 0.0f, 0.0f, VC::Gap));
	PlaceIn(Column, Button, FMargin(0.0f));
	UpdateButtonLook();
}

void URammsViewControl::NativeConstruct()
{
	Super::NativeConstruct();
	if (!PressWatcher.IsValid() && FSlateApplication::IsInitialized() && !IsDesignTime())
	{
		PressWatcher = MakeShared<FRammsViewOutsidePressWatcher>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(PressWatcher);
	}
}

void URammsViewControl::NativeDestruct()
{
	if (PressWatcher.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(PressWatcher);
	}
	PressWatcher.Reset();
	Super::NativeDestruct();
}

void URammsViewControl::HandlePressAnywhere(const FVector2D& ScreenPosition)
{
	if (!bMenuOpen)
	{
		return;
	}
	// On the card, or the button (which toggles it itself): the card stays.
	for (const UWidget* Inside : { static_cast<const UWidget*>(Card.Get()), static_cast<const UWidget*>(Button.Get()) })
	{
		if (Inside && Inside->GetCachedWidget().IsValid() && Inside->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return;
		}
	}
	SetMenuOpen(false);
}

void URammsViewControl::PlaceIn(UPanelWidget* Parent, UWidget* Child, const FMargin& ChildPadding)
{
	Child->RemoveFromParent();
	if (UVerticalBox* AsColumn = Cast<UVerticalBox>(Parent))
	{
		if (UVerticalBoxSlot* ChildSlot = AsColumn->AddChildToVerticalBox(Child))
		{
			ChildSlot->SetHorizontalAlignment(HAlign_Left);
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

UButton* URammsViewControl::MakeRoundButton(FName Name, float Size, UWidget* Content, const FLinearColor& Fill)
{
	UButton* Round = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
	Round->SetStyle(SettingsTheme::FlatButton(Fill, VC::ButtonHover(), VC::ButtonPressed(), Size * 0.5f));
	// Pressed when the finger lands and clicked when it lifts over the button, as the top bar's gear.
	Round->SetClickMethod(EButtonClickMethod::DownAndUp);
	Round->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Size);
	Box->SetHeightOverride(Size);
	SettingsTheme::SetCentredContent(Box, Content);
	Round->SetContent(Box);
	return Round;
}

UWidget* URammsViewControl::MakeEye()
{
	// An eye from rounded boxes, as the zoom button's magnifier: no icon asset. The white of the eye
	// is a ring with half-height ends, and the iris a filled circle in it with a dark pupil.
	constexpr float Width = 64.0f;
	constexpr float Height = 38.0f;
	constexpr float Stroke = 6.0f;
	constexpr float Iris = 22.0f;
	constexpr float Pupil = 8.0f;
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(Width);
	Box->SetHeightOverride(Height);
	Box->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlay* Parts = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
	Box->SetContent(Parts);

	UBorder* Outline = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	FSlateBrush OutlineBrush;
	OutlineBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	OutlineBrush.TintColor = FSlateColor(FLinearColor::Transparent);
	OutlineBrush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(0.0f), FSlateColor(FLinearColor::White), Stroke);
	OutlineBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
	Outline->SetBrush(OutlineBrush);
	if (UOverlaySlot* OutlineSlot = Parts->AddChildToOverlay(Outline))
	{
		OutlineSlot->SetHorizontalAlignment(HAlign_Fill);
		OutlineSlot->SetVerticalAlignment(VAlign_Fill);
	}

	auto Disc = [this](float Size, const FLinearColor& Colour) {
		USizeBox* DiscBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		DiscBox->SetWidthOverride(Size);
		DiscBox->SetHeightOverride(Size);
		UBorder* Fill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
		Fill->SetBrush(SettingsTheme::RoundedBrush(Colour, Size * 0.5f));
		DiscBox->SetContent(Fill);
		return DiscBox;
	};
	VC::Place(Parts, Disc(Iris, FLinearColor::White), (Width - Iris) * 0.5f, (Height - Iris) * 0.5f);
	VC::Place(Parts, Disc(Pupil, VC::ButtonFill().CopyWithNewOpacity(1.0f)), (Width - Pupil) * 0.5f, (Height - Pupil) * 0.5f);
	return Box;
}

void URammsViewControl::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);

	// The views, the panels and the top bar come and go: looked for again every second.
	FindAgainIn -= InDeltaTime;
	if (FindAgainIn <= 0.0f)
	{
		FindAgainIn = 1.0f;
		RammsHudCorner::FindNeighbours(GetWorld(), Panels, TopBar);
		if (!Provider.IsValid())
		{
			// Looking walks the world's actors: in a world without views (a large generated map, say)
			// only every few seconds.
			Provider = URammsVirtualViewsLibrary::FindVirtualViews(this);
			if (Provider.IsValid())
			{
				RefreshViews();
			}
			else
			{
				Views.Reset();
				FindAgainIn = 5.0f;
			}
		}
		else if (bMenuOpen || Views.Num() == 0)
		{
			// The views a project offers may change (a camera spawned late): asked again while open.
			RefreshViews();
		}
	}
	// While the card is open, follow the view in use: the robot or another control may switch it.
	if (bMenuOpen)
	{
		PollActiveIn -= InDeltaTime;
		if (PollActiveIn <= 0.0f)
		{
			PollActiveIn = 0.25f;
			if (UObject* Views_ = Provider.Get())
			{
				ShowActive(IRammsVirtualViews::Execute_GetActiveVirtualView(Views_));
			}
		}
	}

	TopLimit = RammsHudCorner::MeasureTopLimit(TopBar.Get(), MyGeometry, VC::Gap, VC::TopReserve);
	BottomOffset = RammsHudCorner::BottomClearOfPanels(Panels, MyGeometry, false, VC::EdgeMargin, VC::BottomMargin, VC::ButtonSize, VC::Gap, TopLimit);

	const FVector2D Size = MyGeometry.GetLocalSize();
	if (Size.Y > 0.0f
		&& (!Size.Equals(LaidOutSize, 1.0f) || !FMath::IsNearlyEqual(BottomOffset, LaidOutBottom, 0.5f)
			|| !FMath::IsNearlyEqual(TopLimit, LaidOutTop, 1.0f) || !FMath::IsNearlyEqual(DiagramAspect, LaidOutAspect, 0.001f)))
	{
		Relayout(Size);
	}

	const bool bShow = Provider.IsValid() && Views.Num() > 0;
	if (bShow != bButtonShown)
	{
		bButtonShown = bShow;
		UPanelWidget* InUse = bSide ? static_cast<UPanelWidget*>(Row) : static_cast<UPanelWidget*>(Column);
		if (InUse)
		{
			InUse->SetVisibility(bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
		if (!bShow)
		{
			SetMenuOpen(false);
		}
	}
}

void URammsViewControl::RefreshViews()
{
	UObject* Views_ = Provider.Get();
	TArray<FRammsVirtualView> Fresh;
	UTexture2D*				  Picture = nullptr;
	if (Views_)
	{
		Fresh = IRammsVirtualViews::Execute_GetVirtualViews(Views_);
		Picture = IRammsVirtualViews::Execute_GetVirtualViewDiagram(Views_);
	}

	// The picture, and its shape for the card.
	if (Diagram)
	{
		if (Picture && Picture->GetSizeX() > 0 && Picture->GetSizeY() > 0)
		{
			if (Diagram->GetBrush().GetResourceObject() != Picture)
			{
				Diagram->SetBrushFromTexture(Picture, false);
			}
			Diagram->SetVisibility(ESlateVisibility::HitTestInvisible);
			DiagramAspect = static_cast<float>(Picture->GetSizeX()) / static_cast<float>(Picture->GetSizeY());
		}
		else
		{
			Diagram->SetVisibility(ESlateVisibility::Collapsed);
			DiagramAspect = 0.6f;
		}
	}

	bool bSame = Fresh.Num() == Views.Num();
	for (int32 I = 0; bSame && I < Fresh.Num(); ++I)
	{
		bSame = Fresh[I].Id == Views[I].Id && Fresh[I].DiagramPosition.Equals(Views[I].DiagramPosition, 0.001) && Fresh[I].Icon == Views[I].Icon;
	}
	if (!bSame)
	{
		Views = MoveTemp(Fresh);
		RebuildViewButtons();
	}
	ShowActive(Views_ ? IRammsVirtualViews::Execute_GetActiveVirtualView(Views_) : NAME_None);
}

void URammsViewControl::RebuildViewButtons()
{
	for (UButton* Old : ViewButtons)
	{
		if (Old)
		{
			Old->RemoveFromParent();
		}
	}
	ViewButtons.Reset();
	ViewHandlers.Reset();
	for (const FRammsVirtualView& View : Views)
	{
		UWidget* Content = nullptr;
		if (View.Icon)
		{
			UImage* Icon = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());
			Icon->SetBrushFromTexture(View.Icon, false);
			Icon->SetColorAndOpacity(FLinearColor::White);
			Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
			Content = Icon;
		}
		else
		{
			USizeBox* DotBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
			DotBox->SetWidthOverride(18.0f);
			DotBox->SetHeightOverride(18.0f);
			UBorder* Dot = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
			Dot->SetBrush(SettingsTheme::RoundedBrush(FLinearColor::White, 9.0f));
			DotBox->SetContent(Dot);
			DotBox->SetVisibility(ESlateVisibility::HitTestInvisible);
			Content = DotBox;
		}
		UButton* ViewButton = MakeRoundButton(NAME_None, VC::MaxViewButton, Content, VC::ButtonFill());
		ViewButton->SetToolTipText(View.Label);
		URammsViewButtonHandler* Handler = NewObject<URammsViewButtonHandler>(this);
		Handler->Id = View.Id;
		Handler->Control = this;
		ViewButton->OnClicked.AddDynamic(Handler, &URammsViewButtonHandler::HandleClicked);
		VC::Place(DiagramLayer, ViewButton, 0.0f, 0.0f);
		ViewButtons.Add(ViewButton);
		ViewHandlers.Add(Handler);
	}
	PlaceViewButtons();
	ShowActive(ActiveView);
}

void URammsViewControl::PlaceViewButtons()
{
	const float Height = FMath::Max(DiagramHeight, 1.0f);
	const float Width = Height * DiagramAspect;
	const float Size = VC::ViewButtonSize(Height);
	for (int32 I = 0; I < ViewButtons.Num() && I < Views.Num(); ++I)
	{
		UButton* ViewButton = ViewButtons[I];
		if (USizeBox* Box = Cast<USizeBox>(ViewButton->GetContent()))
		{
			Box->SetWidthOverride(Size);
			Box->SetHeightOverride(Size);
			if (UImage* Icon = Cast<UImage>(Box->GetContent()))
			{
				Icon->SetDesiredSizeOverride(FVector2D(Size * 0.58f, Size * 0.58f));
			}
		}
		ViewButton->SetStyle(SettingsTheme::FlatButton(Views[I].Id == ActiveView ? SettingsTheme::Accent() : VC::ButtonFill(), Views[I].Id == ActiveView ? SettingsTheme::AccentHover() : VC::ButtonHover(),
			Views[I].Id == ActiveView ? SettingsTheme::AccentPressed() : VC::ButtonPressed(), Size * 0.5f));
		// Centred on its place on the picture, and kept on it.
		const FVector2D& At = Views[I].DiagramPosition;
		const float		 X = FMath::Clamp(static_cast<float>(At.X) * Width - Size * 0.5f, 0.0f, FMath::Max(Width - Size, 0.0f));
		const float		 Y = FMath::Clamp(static_cast<float>(At.Y) * Height - Size * 0.5f, 0.0f, FMath::Max(Height - Size, 0.0f));
		if (UOverlaySlot* ButtonSlot = Cast<UOverlaySlot>(ViewButton->Slot))
		{
			ButtonSlot->SetPadding(FMargin(X, Y, 0.0f, 0.0f));
		}
	}
}

void URammsViewControl::ShowActive(FName Active)
{
	const bool bChanged = Active != ActiveView;
	ActiveView = Active;
	if (Caption)
	{
		FText Name = LOCTEXT("Views", "Views");
		for (const FRammsVirtualView& View : Views)
		{
			if (View.Id == Active)
			{
				Name = View.Label;
				break;
			}
		}
		Caption->SetText(Name);
	}
	if (bChanged)
	{
		PlaceViewButtons();
	}
}

void URammsViewControl::SwitchTo(FName Id)
{
	if (UObject* Views_ = Provider.Get())
	{
		IRammsVirtualViews::Execute_SetActiveVirtualView(Views_, Id);
		// Shown at once; the poll corrects it if the views did not take it.
		ShowActive(Id);
		PollActiveIn = 0.5f;
	}
}

void URammsViewControl::Relayout(const FVector2D& Size)
{
	LaidOutSize = Size;
	LaidOutBottom = BottomOffset;
	LaidOutTop = TopLimit;
	LaidOutAspect = DiagramAspect;

	// The picture as tall as the room between the button's bottom (risen above the engine panel, if it
	// is up) and the top bar allows, over the button; beside it where that leaves too little, which
	// gives the picture the button's height back. No wider than the screen either.
	const float Room = static_cast<float>(Size.Y) - BottomOffset - TopLimit;
	const float Aspect = FMath::Max(DiagramAspect, 0.1f);
	const float OverWidth = static_cast<float>(Size.X) - VC::EdgeMargin * 2.0f - VC::CardPadding * 2.0f;
	const float SideWidth = OverWidth - VC::ButtonSize - VC::Gap;
	const float Over = FMath::Min(Room - VC::ButtonSize - VC::Gap - VC::CardFixed, OverWidth / Aspect);
	const float Side = FMath::Min(Room - VC::CardFixed, SideWidth / Aspect);
	const bool	bWantSide = Over < VC::MinDiagram && Side > Over;
	const float Fits = FMath::Min(bWantSide ? Side : Over, VC::MaxDiagram);
	DiagramHeight = FMath::Max(Fits, VC::MinDiagram);
	if (DiagramBox)
	{
		DiagramBox->SetHeightOverride(DiagramHeight);
		DiagramBox->SetWidthOverride(DiagramHeight * Aspect);
	}
	// No room even for the smallest picture (a short screen at a large interface size): the card is
	// drawn smaller, from its bottom corner by the button, to stay on screen and under the top bar.
	if (Card)
	{
		const float Scale = Fits < VC::MinDiagram ? FMath::Clamp((FMath::Max(Fits, 1.0f) + VC::CardFixed) / (VC::MinDiagram + VC::CardFixed), 0.25f, 1.0f) : 1.0f;
		Card->SetRenderTransformPivot(FVector2D(0.0f, 1.0f));
		Card->SetRenderScale(FVector2D(Scale, Scale));
	}
	PlaceViewButtons();

	if (bWantSide != bSide || !Card || !Card->GetParent())
	{
		bSide = bWantSide;
		if (bSide)
		{
			PlaceIn(Row, Button, FMargin(0.0f));
			PlaceIn(Row, Card, FMargin(VC::Gap, 0.0f, 0.0f, 0.0f));
		}
		else
		{
			PlaceIn(Column, Card, FMargin(0.0f, 0.0f, 0.0f, VC::Gap));
			PlaceIn(Column, Button, FMargin(0.0f));
		}
		const ESlateVisibility Shown = bButtonShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		Column->SetVisibility(bSide ? ESlateVisibility::Collapsed : Shown);
		Row->SetVisibility(bSide ? Shown : ESlateVisibility::Collapsed);
	}
	for (UPanelWidget* Container : { static_cast<UPanelWidget*>(Column), static_cast<UPanelWidget*>(Row) })
	{
		if (UOverlaySlot* ContainerSlot = Container ? Cast<UOverlaySlot>(Container->Slot) : nullptr)
		{
			ContainerSlot->SetPadding(FMargin(VC::EdgeMargin, 0.0f, 0.0f, BottomOffset));
		}
	}
}

void URammsViewControl::SetMenuOpen(bool bOpen)
{
	bMenuOpen = bOpen && bButtonShown;
	if (bMenuOpen)
	{
		RefreshViews();
		PollActiveIn = 0.25f;
	}
	if (Card)
	{
		Card->SetVisibility(bMenuOpen ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	}
	UpdateButtonLook();
}

TArray<FName> URammsViewControl::GetMenuViews() const
{
	TArray<FName> Ids;
	for (const FRammsVirtualView& View : Views)
	{
		Ids.Add(View.Id);
	}
	return Ids;
}

bool URammsViewControl::SimulateViewTap(FName Id)
{
	for (const FRammsVirtualView& View : Views)
	{
		if (View.Id == Id)
		{
			SwitchTo(Id);
			return true;
		}
	}
	return false;
}

void URammsViewControl::UpdateButtonLook()
{
	if (Button)
	{
		// The accent while the card is open, as a toggled button.
		Button->SetStyle(bMenuOpen ? SettingsTheme::FlatButton(SettingsTheme::Accent(), SettingsTheme::AccentHover(), SettingsTheme::AccentPressed(), VC::ButtonSize * 0.5f)
								   : SettingsTheme::FlatButton(VC::ButtonFill(), VC::ButtonHover(), VC::ButtonPressed(), VC::ButtonSize * 0.5f));
	}
}

void URammsViewControl::HandleButtonClicked()
{
	SetMenuOpen(!bMenuOpen);
}

FReply URammsViewControl::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsViewControl::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsViewControl::NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent)
{
	return FReply::Handled();
}

FReply URammsViewControl::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
