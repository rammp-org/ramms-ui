// RammsArmButtons.cpp

#include "UI/RammsArmButtons.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Engine/Engine.h"
#include "RammsBridgeSubsystem.h"
#include "RammsSettingsSubsystem.h"
#include "RammsSettingsTheme.h"
#include "UI/RammsHudCorner.h"
#include "UI/RammsViewControl.h"

namespace SettingsTheme = RammsSettingsTheme;

const FString URammsArmButtons::HomeArmAction = TEXT("home_arm");
const FString URammsArmButtons::ToggleGripperAction = TEXT("toggle_gripper");

namespace RammsArmButtonsPrivate
{
	// Slate units, as the zoom and view buttons': the viewport's DPI scale and the interface size multiply them.
	constexpr float ButtonSize = 112.0f;
	constexpr float BottomMargin = 56.0f;
	/** Between the two buttons. */
	constexpr float Spacing = 28.0f;
	constexpr float Gap = 18.0f;
	constexpr float TopReserve = 160.0f;
	/** How long a button stays lit after a tap (seconds). */
	constexpr float LitSeconds = 0.35f;
	/** The icons' line width. */
	constexpr float Stroke = 7.0f;

	/** The zoom and view buttons' fill: the top bar's navy, a little see-through over the scene. */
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

	inline FButtonStyle Look(bool bLit)
	{
		return bLit ? SettingsTheme::FlatButton(SettingsTheme::Accent(), SettingsTheme::AccentHover(), SettingsTheme::AccentPressed(), ButtonSize * 0.5f)
					: SettingsTheme::FlatButton(ButtonFill(), ButtonHover(), ButtonPressed(), ButtonSize * 0.5f);
	}
} // namespace RammsArmButtonsPrivate

namespace AB = RammsArmButtonsPrivate;

void URammsArmButtons::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// Only the buttons take presses; the rest of the screen is the HUD's and the scene's.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ArmRoot"));
	Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	WidgetTree->RootWidget = Root;

	Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ArmRow"));
	Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (UOverlaySlot* RowSlot = Root->AddChildToOverlay(Row))
	{
		RowSlot->SetHorizontalAlignment(HAlign_Center);
		RowSlot->SetVerticalAlignment(VAlign_Bottom);
		RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AB::BottomMargin));
	}
	BottomOffset = AB::BottomMargin;

	HomeButton = MakeRoundButton(TEXT("HomeArmButton"), MakeHouse());
	HomeButton->OnClicked.AddDynamic(this, &URammsArmButtons::HandleHomeClicked);
	GripperButton = MakeRoundButton(TEXT("ToggleGripperButton"), MakeGripper());
	GripperButton->OnClicked.AddDynamic(this, &URammsArmButtons::HandleGripperClicked);
	if (UHorizontalBoxSlot* HomeSlot = Row->AddChildToHorizontalBox(HomeButton))
	{
		HomeSlot->SetPadding(FMargin(0.0f, 0.0f, AB::Spacing, 0.0f));
	}
	Row->AddChildToHorizontalBox(GripperButton);
	UpdateLook();
}

UButton* URammsArmButtons::MakeRoundButton(FName Name, UWidget* Content)
{
	UButton* Round = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
	Round->SetStyle(AB::Look(false));
	// Pressed when the finger lands and clicked when it lifts over the button, as the zoom and view buttons.
	Round->SetClickMethod(EButtonClickMethod::DownAndUp);
	Round->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetWidthOverride(AB::ButtonSize);
	Box->SetHeightOverride(AB::ButtonSize);
	SettingsTheme::SetCentredContent(Box, Content);
	Round->SetContent(Box);
	return Round;
}

namespace RammsArmButtonsPrivate
{
	/**
	 * A white bar W x H with rounded ends, its top left at (X, Y) on Parts, turned AngleDegrees
	 * clockwise about its centre. The icons are drawn from these, as the zoom button's magnifier and
	 * the view button's eye are from rounded boxes: no icon asset. A canvas, not an overlay: a piece
	 * keeps its size where it reaches past the icon's edge (a turned bar's box does), rather than
	 * being cut short.
	 */
	inline void Bar(UWidgetTree* Tree, UCanvasPanel* Parts, float X, float Y, float W, float H, float AngleDegrees = 0.0f)
	{
		UBorder* Fill = Tree->ConstructWidget<UBorder>(UBorder::StaticClass());
		Fill->SetBrush(SettingsTheme::RoundedBrush(FLinearColor::White, FMath::Min(W, H) * 0.5f));
		if (AngleDegrees != 0.0f)
		{
			Fill->SetRenderTransformAngle(AngleDegrees);
		}
		if (UCanvasPanelSlot* ChildSlot = Parts->AddChildToCanvas(Fill))
		{
			ChildSlot->SetAutoSize(false);
			ChildSlot->SetPosition(FVector2D(X, Y));
			ChildSlot->SetSize(FVector2D(W, H));
		}
	}

	/** A Stroke-wide line from (X0, Y0) to (X1, Y1) on Parts, with round ends centred on those points. */
	inline void Segment(UWidgetTree* Tree, UCanvasPanel* Parts, float X0, float Y0, float X1, float Y1)
	{
		const FVector2D From(X0, Y0);
		const FVector2D To(X1, Y1);
		const FVector2D Mid = (From + To) * 0.5f;
		const float		Length = static_cast<float>(FVector2D::Distance(From, To)) + Stroke;
		const float		Angle = FMath::RadiansToDegrees(FMath::Atan2(Y1 - Y0, X1 - X0));
		Bar(Tree, Parts, static_cast<float>(Mid.X) - Length * 0.5f, static_cast<float>(Mid.Y) - Stroke * 0.5f, Length, Stroke, Angle);
	}

	inline UCanvasPanel* IconCanvas(UWidgetTree* Tree, float W, float H, USizeBox*& OutBox)
	{
		OutBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		OutBox->SetWidthOverride(W);
		OutBox->SetHeightOverride(H);
		OutBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		UCanvasPanel* Parts = Tree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass());
		OutBox->SetContent(Parts);
		return Parts;
	}
} // namespace RammsArmButtonsPrivate

UWidget* URammsArmButtons::MakeHouse()
{
	// A house: a roof of two bars meeting at the top, two walls, a floor and a door.
	constexpr float Width = 68.0f;
	constexpr float Height = 60.0f;
	constexpr float S = AB::Stroke;
	USizeBox* Box = nullptr;
	UCanvasPanel* Parts = AB::IconCanvas(WidgetTree, Width, Height, Box);

	// Roof: each bar runs RoofLength from the apex, down and out at RoofAngle.
	constexpr float RoofAngle = 40.0f;
	constexpr float RoofLength = 40.0f;
	const FVector2D Apex(Width * 0.5f, S * 0.5f + 1.0f);
	const FVector2D Down = FVector2D(FMath::Cos(FMath::DegreesToRadians(RoofAngle)), FMath::Sin(FMath::DegreesToRadians(RoofAngle))) * (RoofLength * 0.5f);
	const FVector2D LeftCentre = Apex + FVector2D(-Down.X, Down.Y);
	const FVector2D RightCentre = Apex + Down;
	// A level bar turned clockwise by A points along (cos A, sin A), y down: the left bar rises to
	// the apex (-RoofAngle), the right one falls from it (+RoofAngle).
	AB::Bar(WidgetTree, Parts, LeftCentre.X - RoofLength * 0.5f, LeftCentre.Y - S * 0.5f, RoofLength, S, -RoofAngle);
	AB::Bar(WidgetTree, Parts, RightCentre.X - RoofLength * 0.5f, RightCentre.Y - S * 0.5f, RoofLength, S, RoofAngle);

	// Walls, under the roof's eaves, and the floor.
	constexpr float WallInset = 13.0f;
	constexpr float WallTop = 25.0f;
	AB::Bar(WidgetTree, Parts, WallInset, WallTop, S, Height - WallTop);
	AB::Bar(WidgetTree, Parts, Width - WallInset - S, WallTop, S, Height - WallTop);
	AB::Bar(WidgetTree, Parts, WallInset, Height - S, Width - WallInset * 2.0f, S);

	// The door, standing on the floor.
	constexpr float DoorWidth = 14.0f;
	constexpr float DoorHeight = 21.0f;
	AB::Bar(WidgetTree, Parts, (Width - DoorWidth) * 0.5f, Height - DoorHeight, DoorWidth, DoorHeight);
	return Box;
}

UWidget* URammsArmButtons::MakeGripper()
{
	// A two-finger gripper seen from the side, holding a ball: the wrist, the palm across it, and a
	// finger down from each end of the palm with its tip turned in under the ball.
	constexpr float Width = 64.0f;
	constexpr float Height = 60.0f;
	USizeBox* Box = nullptr;
	UCanvasPanel* Parts = AB::IconCanvas(WidgetTree, Width, Height, Box);

	const float Half = AB::Stroke * 0.5f;
	constexpr float PalmY = 15.0f;
	constexpr float Side = 6.0f;	 // the fingers, in from each side
	constexpr float KnuckleY = 42.0f; // where the fingers turn in
	constexpr float Tip = 16.0f;	 // the fingertips, in from each side
	const float		TipY = Height - Half;
	AB::Segment(WidgetTree, Parts, Width * 0.5f, Half, Width * 0.5f, PalmY);   // wrist
	AB::Segment(WidgetTree, Parts, Side, PalmY, Width - Side, PalmY);		   // palm
	AB::Segment(WidgetTree, Parts, Side, PalmY, Side, KnuckleY);			   // left finger
	AB::Segment(WidgetTree, Parts, Side, KnuckleY, Tip, TipY);
	AB::Segment(WidgetTree, Parts, Width - Side, PalmY, Width - Side, KnuckleY); // right finger
	AB::Segment(WidgetTree, Parts, Width - Side, KnuckleY, Width - Tip, TipY);

	// The ball between the fingers.
	constexpr float Ball = 18.0f;
	constexpr float BallY = 41.0f;
	AB::Bar(WidgetTree, Parts, (Width - Ball) * 0.5f, BallY - Ball * 0.5f, Ball, Ball);
	return Box;
}

void URammsArmButtons::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);

	// The panels and the top bar come and go with the HUD: looked for again every second.
	FindAgainIn -= InDeltaTime;
	if (FindAgainIn <= 0.0f)
	{
		FindAgainIn = 1.0f;
		RammsHudCorner::FindNeighbours(GetWorld(), Panels, TopBar);
	}

	// The view button's card covers the bottom of the screen while it is open: step aside.
	bool bViewCardOpen = false;
	if (const URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		const URammsViewControl* View = Settings->GetViewControl();
		bViewCardOpen = View && View->IsMenuOpen();
	}
	const bool bShow = !bViewCardOpen;
	if (bShow != bButtonsShown && Row)
	{
		bButtonsShown = bShow;
		Row->SetVisibility(bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}

	const float TopLimit = RammsHudCorner::MeasureTopLimit(TopBar.Get(), MyGeometry, AB::Gap, AB::TopReserve);
	const float RowWidth = AB::ButtonSize * 2.0f + AB::Spacing;
	const float RowLeft = static_cast<float>(MyGeometry.GetLocalSize().X - RowWidth) * 0.5f;
	BottomOffset = RammsHudCorner::BottomClearOfPanelsSpan(Panels, MyGeometry, RowLeft, RowWidth, AB::BottomMargin, AB::ButtonSize, AB::Gap, TopLimit);
	if (UOverlaySlot* RowSlot = Row ? Cast<UOverlaySlot>(Row->Slot) : nullptr)
	{
		if (!FMath::IsNearlyEqual(RowSlot->GetPadding().Bottom, BottomOffset, 0.5f))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomOffset));
		}
	}

	HomeLit = FMath::Max(0.0f, HomeLit - InDeltaTime);
	GripperLit = FMath::Max(0.0f, GripperLit - InDeltaTime);
	if ((HomeLit > 0.0f) != bHomeLitShown || (GripperLit > 0.0f) != bGripperLitShown)
	{
		UpdateLook();
	}
}

bool URammsArmButtons::SimulateTap(const FString& Action)
{
	if (Action == HomeArmAction)
	{
		HandleHomeClicked();
		return true;
	}
	if (Action == ToggleGripperAction)
	{
		HandleGripperClicked();
		return true;
	}
	return false;
}

void URammsArmButtons::HandleHomeClicked()
{
	++HomeTaps;
	Send(HomeArmAction, HomeButton);
}

void URammsArmButtons::HandleGripperClicked()
{
	++GripperTaps;
	Send(ToggleGripperAction, GripperButton);
}

void URammsArmButtons::Send(const FString& Action, UButton* Which)
{
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->PostArmControl(Action);
	}
	(Which == HomeButton ? HomeLit : GripperLit) = AB::LitSeconds;
	UpdateLook();
}

void URammsArmButtons::UpdateLook()
{
	bHomeLitShown = HomeLit > 0.0f;
	bGripperLitShown = GripperLit > 0.0f;
	if (HomeButton)
	{
		HomeButton->SetStyle(AB::Look(bHomeLitShown));
	}
	if (GripperButton)
	{
		GripperButton->SetStyle(AB::Look(bGripperLitShown));
	}
}
