// RammsCameraPoseDebug.h
//
// A debugging aid: marks where each camera's received transform (its extrinsics, from the robot's
// TF) puts it on the chair, so a wrong one can be seen at a glance. For every camera projector of
// the world's projection managers (URammsCameraProjectionManager) it draws, in the 3D view, the
// camera's axes (forward red, right green, up blue), the edges of its view out to ViewDepthCM, and
// its name with its position from the chair's origin, in metres, in the robot's convention (x
// forward, y left, z up), as a label in the UI at the far end of its view (so cameras looking
// different ways spread their labels out). The chair's origin (base_link, for the robot's
// transforms) gets longer axes: forward red, left green, up blue.
//
// The lines are a ULineBatchComponent of its own, drawn over the scene (not hidden by the chair),
// which works in every build configuration (the DrawDebug functions are compiled out of Shipping).
// The labels are painted in screen space like the detection labels (URammsDetectionWorldLabels).
//
// URammsSettingsSubsystem puts it on the viewport, under the HUD's buttons, while the operator's
// "Camera positions" setting is on (off by default). It takes no input.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsCameraPoseDebug.generated.h"

class ULineBatchComponent;
class URammsCameraProjectorComponent;

UCLASS(NotBlueprintable)
class RAMMSUI_API URammsCameraPoseDebug : public UUserWidget
{
	GENERATED_BODY()

public:
	/** How far out each camera's view is drawn, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Debug", meta = (ClampMin = "1"))
	float ViewDepthCM = 30.0f;

	/** The forward axis' length, in cm; the other two are 60 % of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Debug", meta = (ClampMin = "1"))
	float AxisLengthCM = 25.0f;

	/** Line thickness, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Debug", meta = (ClampMin = "0"))
	float LineThicknessCM = 0.8f;

	/** For tests: the cameras marked at the last tick, by stream ID. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Debug")
	TArray<FString> GetMarkedCameras() const;

	/** For tests: where the last tick put StreamID's camera from the chair's origin (m; x forward, y left, z up); false if it is not marked. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Debug")
	bool GetMarkedPosition(const FString& StreamID, FVector& OutMetres) const;

protected:
	virtual void  NativeOnInitialized() override;
	virtual void  NativeDestruct() override;
	virtual void  NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	struct FMarked
	{
		FString		 StreamID;
		FVector		 Location = FVector::ZeroVector;
		FVector		 LabelAnchor = FVector::ZeroVector;
		FVector		 ChairMetres = FVector::ZeroVector;
		FLinearColor Colour = FLinearColor::White;
	};

	void DrawCamera(const URammsCameraProjectorComponent& Projector, const FLinearColor& Colour);

	/** The lines, drawn over the scene; registered with the world, owned by no actor. */
	UPROPERTY(Transient)
	TObjectPtr<ULineBatchComponent> Lines;

	TArray<FMarked> Marked;
};
