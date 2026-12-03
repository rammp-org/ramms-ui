// RammsCameraOverlayPortal.h
//
// The camera overlay (RAMMS_PassThroughPortal's parent class): sizes the frame around its camera
// image for the operator's Camera overlay image setting (URammsUserSettings::CameraOverlayFit).
//
// - Fill: the frame keeps its designed size (a square) and the image fills it, cut off at the sides
//   when it is wider.
// - Fit: the frame is as wide as designed and as tall as the image's shape makes it, so the whole
//   image shows with no borders. The scale box around the frame then fits it to the screen: the full
//   width in portrait, or as large as fits where that would be too tall.
//
// The frame is the nearest size box around the camera widget (the first URammsCameraWidget in the
// tree); the image's shape is the camera's current frame (URammsCameraWidget::GetImageSize). Until a
// frame arrives, the frame keeps its designed size. It follows a change of source (the scene camera's
// image may have another shape) as the frames come.
//
// The frame also moves and resizes when the room around it changes: the engine panel sliding in below
// it (URammsRevealBox), the open animation, a switch between Fill and Fit. While it does, and for
// SettleSeconds after, a press on the overlay (its image, markers, selector) is dropped, so a tap
// aimed at something that then moved isn't sent; it doesn't fall through to the tap outside either. A
// press on the image already under way when it starts moving is cancelled.
//
// A badge at the bottom left of the image says when it isn't live: "No image yet" before the camera's
// first frame, "Last image 12 s ago" once its newest frame is FrameAgeBadgeAfterSeconds old (the robot
// stopped sending, or sends this camera only now and then).

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsUserSettings.h"
#include "RammsCameraOverlayPortal.generated.h"

class URammsCameraWidget;
class USizeBox;

UCLASS(meta = (DisplayName = "Ramms Camera Overlay Portal"))
class RAMMSUI_API URammsCameraOverlayPortal : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Size the frame for the setting and the image now (it also does so as it ticks). */
	UFUNCTION(BlueprintCallable, Category = "Camera Overlay")
	void UpdateFrame();

	/** The frame's size now, in its own units (the designed size in Fill, or before a frame arrives). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	FVector2D GetFrameSize() const;

	/** The frame's designed size (Fill). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	FVector2D GetDesignedFrameSize() const { return DesignedSize; }

	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	URammsCameraWidget* GetCameraWidget() const { return Camera.Get(); }

	/** Drop presses on the overlay while its frame is moving or resizing (and SettleSeconds after). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera Overlay")
	bool bIgnorePressesWhileMoving = true;

	/** How long after the frame stops moving presses are still dropped, in seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera Overlay", meta = (ClampMin = "0"))
	float SettleSeconds = 0.15f;

	/** Whether the frame is moving or resizing now (or stopped less than SettleSeconds ago). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	bool IsFrameMoving() const;

	/** Show the badge that says how old the image is when it stops being live. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera Overlay")
	bool bShowFrameAge = true;

	/** The badge shows once the newest frame is this old, in seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera Overlay", meta = (ClampMin = "0.5", EditCondition = "bShowFrameAge"))
	float FrameAgeBadgeAfterSeconds = 2.0f;

	/** What the age badge says now; empty while it is hidden (for tests). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	FText GetFrameAgeText() const;

	/** How many presses were dropped because the frame was moving (for tests). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	int32 GetPressesIgnored() const { return PressesIgnored; }

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnPreviewMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	void FindFrame();
	void WatchFrameMoves();
	void BuildAgeBadge();
	void UpdateAgeBadge();

	TWeakObjectPtr<URammsCameraWidget> Camera;
	TWeakObjectPtr<USizeBox>		   Frame;
	FVector2D						   DesignedSize = FVector2D::ZeroVector;
	FVector2D						   LastFramePosition = FVector2D::ZeroVector;
	FVector2D						   LastFrameSize = FVector2D::ZeroVector;
	double							   LastMoveTime = -1.0e9;
	bool							   bWasMoving = false;
	bool							   bMovedThisTick = false;
	int32							   PressesIgnored = 0;

	UPROPERTY(Transient)
	TObjectPtr<class UBorder> AgeBadge;

	UPROPERTY(Transient)
	TObjectPtr<class UTextBlock> AgeText;

	FString LastAgeString;
};
