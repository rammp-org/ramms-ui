// RammsCameraOverlaySourceSelector.h
//
// The choice above the camera overlay's image: what the overlay's camera shows, the robot's view
// (Ramms Camera Streams' engine overlay set: its image and the objects the robot gave it) or the
// scene camera (the scene set: the scene image and its objects). It switches the camera widget of
// the user widget it is placed in (the first URammsCameraWidget in that widget's tree) with
// URammsCameraWidget::SetStreamSet.
//
// When the robot opens the overlay (the bridge's OpenCameraFeed), it goes back to the robot's view:
// the robot opens it to show something on that image. The user's own opens (the camera button)
// keep the last choice.
//
// A press on it (its backing included) is its own: it never reaches the tap-outside button behind
// the overlay, so a near miss on an option doesn't close the overlay.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsCameraStreamSettings.h"
#include "RammsCameraOverlaySourceSelector.generated.h"

class URammsCameraWidget;
class URammsSettingsSegmented;
class USizeBox;

UCLASS(meta = (DisplayName = "Ramms Camera Overlay Source Selector"))
class RAMMSUI_API URammsCameraOverlaySourceSelector : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The choice's width, in Slate units (and any scale box it sits in on top). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera Overlay")
	float SelectorWidth = 560.0f;

	/** Go back to the robot's view whenever the robot opens the overlay. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Camera Overlay")
	bool bRobotViewWhenRobotOpens = true;

	/** Show the robot's view (EngineOverlay) or the scene camera (Scene) on the overlay's camera. */
	UFUNCTION(BlueprintCallable, Category = "Camera Overlay")
	void SelectSource(ERammsCameraStreamSet Source);

	/** What the overlay's camera shows now. */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	ERammsCameraStreamSet GetSelectedSource() const;

	/** The camera widget this switches (found in the owning widget's tree when constructed). */
	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	URammsCameraWidget* GetCameraWidget() const { return Camera.Get(); }

	UFUNCTION(BlueprintPure, Category = "Camera Overlay")
	URammsSettingsSegmented* GetSegmentedControl() const { return Segmented; }

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent) override;

private:
	UFUNCTION()
	void HandleCameraFeedRequested(bool bOpen);

	void FindCamera();
	void ShowSelection();

	UPROPERTY(Transient)
	TObjectPtr<USizeBox> Box;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsSegmented> Segmented;

	TWeakObjectPtr<URammsCameraWidget> Camera;
};
