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

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void FindFrame();

	TWeakObjectPtr<URammsCameraWidget> Camera;
	TWeakObjectPtr<USizeBox>		   Frame;
	FVector2D						   DesignedSize = FVector2D::ZeroVector;
};
