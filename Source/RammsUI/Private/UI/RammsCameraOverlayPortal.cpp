// RammsCameraOverlayPortal.cpp

#include "UI/RammsCameraOverlayPortal.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "RammsSettingsTheme.h"
#include "HAL/PlatformTime.h"
#include "UI/RammsCameraWidget.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsCameraOverlayPortal, Log, All);

#define LOCTEXT_NAMESPACE "RammsCameraOverlayPortal"

void URammsCameraOverlayPortal::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	FindFrame();
	BuildAgeBadge();
}

void URammsCameraOverlayPortal::BuildAgeBadge()
{
	// In the frame, over the image (the frame's overlay holds the image and its border), so it scales
	// and moves with it. Taps go through it to the image.
	UOverlay* Layers = Frame.IsValid() ? Cast<UOverlay>(Frame->GetContent()) : nullptr;
	if (!Layers || !WidgetTree || AgeBadge)
	{
		return;
	}
	AgeBadge = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("FrameAgeBadge"));
	AgeBadge->SetBrush(RammsSettingsTheme::RoundedBrush(FLinearColor(0.04f, 0.05f, 0.08f, 0.82f), 26.0f));
	AgeBadge->SetPadding(FMargin(18.0f, 8.0f, 22.0f, 8.0f));
	AgeBadge->SetVisibility(ESlateVisibility::Collapsed);

	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("FrameAgeRow"));
	AgeBadge->SetContent(Row);

	// An amber dot: not live, as the settings' connection rows mark a stream that stopped
	UBorder* Dot = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("FrameAgeDot"));
	Dot->SetBrush(RammsSettingsTheme::RoundedBrush(RammsSettingsTheme::StatusIdle(), 8.0f));
	USizeBox* DotSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FrameAgeDotSize"));
	DotSize->SetWidthOverride(16.0f);
	DotSize->SetHeightOverride(16.0f);
	DotSize->SetContent(Dot);
	if (UHorizontalBoxSlot* DotSlot = Row->AddChildToHorizontalBox(DotSize))
	{
		DotSlot->SetVerticalAlignment(VAlign_Center);
		DotSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}

	AgeText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("FrameAgeText"));
	AgeText->SetFont(RammsSettingsTheme::Font(26.0f));
	AgeText->SetColorAndOpacity(FSlateColor(RammsSettingsTheme::TextPrimary()));
	if (UHorizontalBoxSlot* TextSlot = Row->AddChildToHorizontalBox(AgeText))
	{
		TextSlot->SetVerticalAlignment(VAlign_Center);
	}

	if (UOverlaySlot* BadgeSlot = Layers->AddChildToOverlay(AgeBadge))
	{
		BadgeSlot->SetHorizontalAlignment(HAlign_Left);
		BadgeSlot->SetVerticalAlignment(VAlign_Bottom);
		BadgeSlot->SetPadding(FMargin(28.0f, 0.0f, 0.0f, 28.0f));
	}
}

FText URammsCameraOverlayPortal::GetFrameAgeText() const
{
	return AgeBadge && AgeText && AgeBadge->GetVisibility() != ESlateVisibility::Collapsed ? AgeText->GetText() : FText::GetEmpty();
}

void URammsCameraOverlayPortal::UpdateAgeBadge()
{
	if (!AgeBadge || !AgeText)
	{
		return;
	}
	const URammsCameraWidget* Found = Camera.Get();
	const float				  Age = Found ? Found->GetFrameAgeSeconds() : -1.0f;
	FText					  Text;
	if (bShowFrameAge && Found)
	{
		if (Age < 0.0f)
		{
			Text = LOCTEXT("NoImage", "No image yet");
		}
		else if (Age >= FrameAgeBadgeAfterSeconds)
		{
			const int32 Seconds = FMath::FloorToInt(Age);
			Text = Seconds < 60	   ? FText::Format(LOCTEXT("AgeSeconds", "Last image {0} s ago"), Seconds)
				: Seconds < 3600 ? FText::Format(LOCTEXT("AgeMinutes", "Last image {0} min ago"), Seconds / 60)
								 : FText::Format(LOCTEXT("AgeHours", "Last image {0} h ago"), Seconds / 3600);
		}
	}
	const FString Shown = Text.ToString();
	if (Shown == LastAgeString)
	{
		return;
	}
	LastAgeString = Shown;
	if (Shown.IsEmpty())
	{
		AgeBadge->SetVisibility(ESlateVisibility::Collapsed);
	}
	else
	{
		AgeText->SetText(Text);
		AgeBadge->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
}

void URammsCameraOverlayPortal::NativeConstruct()
{
	Super::NativeConstruct();
	UpdateFrame();
}

void URammsCameraOverlayPortal::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// Only while it is on screen (a hidden widget isn't ticked); a new frame shape or setting takes a
	// frame to show.
	UpdateFrame();
	WatchFrameMoves();
	UpdateAgeBadge();
}

void URammsCameraOverlayPortal::WatchFrameMoves()
{
	const USizeBox* Box = Frame.Get();
	if (!Box)
	{
		return;
	}
	// Where the frame is drawn, in desktop pixels: its layout and any render transform (the open
	// animation) both count.
	const FGeometry& Geometry = Box->GetCachedGeometry();
	const FVector2D	 Position = Geometry.GetAbsolutePosition();
	const FVector2D	 Size = Geometry.GetAbsoluteSize();
	const bool		 bMoved = LastFrameSize.X > 0.0 && Size.X > 0.0
		&& (!Position.Equals(LastFramePosition, 0.5) || !Size.Equals(LastFrameSize, 0.5));
	LastFramePosition = Position;
	LastFrameSize = Size;
	bMovedThisTick = bMoved;
	if (bMoved)
	{
		LastMoveTime = FPlatformTime::Seconds();
		if (!bWasMoving)
		{
			bWasMoving = true;
			// A press on the image already under way was aimed at where the image was.
			URammsCameraWidget* Found = Camera.Get();
			if (bIgnorePressesWhileMoving && Found)
			{
				Found->CancelImagePress();
			}
		}
	}
	else if (bWasMoving && !IsFrameMoving())
	{
		bWasMoving = false;
	}
}

bool URammsCameraOverlayPortal::IsFrameMoving() const
{
	// Moving now, or stopped less than SettleSeconds ago (0: only while it moves).
	return bMovedThisTick || FPlatformTime::Seconds() - LastMoveTime < FMath::Max(SettleSeconds, 0.0f);
}

FReply URammsCameraOverlayPortal::NativeOnPreviewMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// The preview comes before the image, a marker or the selector get the press (touch too): handled
	// here, none of them sees it, and it doesn't bubble on to the tap outside.
	if (bIgnorePressesWhileMoving && IsFrameMoving())
	{
		++PressesIgnored;
		UE_LOG(LogRammsCameraOverlayPortal, Log, TEXT("[%s] Press dropped: the overlay is moving"), *GetName());
		return FReply::Handled();
	}
	return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

void URammsCameraOverlayPortal::FindFrame()
{
	if (Frame.IsValid() || !WidgetTree)
	{
		return;
	}
	WidgetTree->ForEachWidget([this](UWidget* Widget) {
		if (!Camera.IsValid())
		{
			if (URammsCameraWidget* Found = Cast<URammsCameraWidget>(Widget))
			{
				Camera = Found;
			}
		}
	});
	for (UPanelWidget* Parent = Camera.IsValid() ? Camera->GetParent() : nullptr; Parent; Parent = Parent->GetParent())
	{
		if (USizeBox* Box = Cast<USizeBox>(Parent))
		{
			Frame = Box;
			DesignedSize = FVector2D(Box->GetWidthOverride(), Box->GetHeightOverride());
			break;
		}
	}
	if (!Frame.IsValid() || DesignedSize.X <= 0.0 || DesignedSize.Y <= 0.0)
	{
		UE_LOG(LogRammsCameraOverlayPortal, Warning, TEXT("[%s] No sized frame around the camera: the Fit setting does nothing here"), *GetName());
		Frame = nullptr;
	}
}

FVector2D URammsCameraOverlayPortal::GetFrameSize() const
{
	const USizeBox* Box = Frame.Get();
	return Box ? FVector2D(Box->GetWidthOverride(), Box->GetHeightOverride()) : FVector2D::ZeroVector;
}

void URammsCameraOverlayPortal::UpdateFrame()
{
	FindFrame();
	USizeBox* Box = Frame.Get();
	if (!Box)
	{
		return;
	}
	float Height = DesignedSize.Y;
	const URammsCameraWidget* Found = Camera.Get();
	const FVector2D			  Image = Found ? Found->GetImageSize() : FVector2D::ZeroVector;
	if (URammsUserSettings::Get()->CameraOverlayFit == ERammsCameraOverlayFit::Fit && Image.X >= 1.0 && Image.Y >= 1.0)
	{
		// The designed width, the image's shape: no borders, nothing cut off.
		Height = static_cast<float>(DesignedSize.X * Image.Y / Image.X);
	}
	if (!FMath::IsNearlyEqual(Box->GetHeightOverride(), Height, 0.5f))
	{
		Box->SetHeightOverride(Height);
	}
}

#undef LOCTEXT_NAMESPACE
