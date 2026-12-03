// RammsCameraOverlayLibrary.h
//
// Who opens and closes the camera overlay (the "portal" W_RAMMS_UI shows over the 3D view). Every
// open and close goes through URammsBridgeSubsystem's camera-feed state, so there is one answer to
// "is it open", whoever asked: the robot (the bridge's OpenCameraFeed / CloseCameraFeed), the camera
// button in the top bar, a tap on a POI, or a tap outside the overlay. W_RAMMS_UI shows and hides the
// overlay in its OnCameraFeedRequested handler, and calls these for the user's own actions.
//
// The "Robot controls the camera overlay" setting (URammsUserSettings::bRobotControlsCameraOverlay)
// stops a tap outside the overlay from closing it. The camera button always works: it is an
// explicit control, where a tap outside is easily a stray one.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RammsCameraOverlayLibrary.generated.h"

UCLASS()
class RAMMSUI_API URammsCameraOverlayLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Whether the camera overlay is open (the last open or close asked for, by anyone). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Camera Overlay")
	static bool IsCameraOverlayOpen();

	/** The camera button: open the overlay if it is closed, close it if it is open. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Camera Overlay")
	static void ToggleCameraOverlay();

	/** A user action that opens the overlay (a tap on a POI). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Camera Overlay")
	static void OpenCameraOverlay();

	/**
	 * A tap outside the overlay: closes it, unless the robot controls it (the setting). True if it
	 * closed it.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Camera Overlay")
	static bool CloseCameraOverlayOnTapOutside();

	/** Whether a tap outside the overlay closes it: false while the robot controls the overlay. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Camera Overlay")
	static bool CanTapOutsideCloseCameraOverlay();
};
