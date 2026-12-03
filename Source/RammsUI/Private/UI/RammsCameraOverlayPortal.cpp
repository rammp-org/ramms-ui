// RammsCameraOverlayPortal.cpp

#include "UI/RammsCameraOverlayPortal.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "HAL/PlatformTime.h"
#include "UI/RammsCameraWidget.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsCameraOverlayPortal, Log, All);

void URammsCameraOverlayPortal::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	FindFrame();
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
	if (bMoved)
	{
		LastMoveTime = FPlatformTime::Seconds();
		if (!bWasMoving)
		{
			bWasMoving = true;
			// A press on the image already under way was aimed at where the image was.
			if (URammsCameraWidget* Found = Camera.Get())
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
	return FPlatformTime::Seconds() - LastMoveTime < FMath::Max(SettleSeconds, 0.0f);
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
