// RammsCameraZoom.h
//
// A camera the operator can zoom without a pinch: what the zoom button (URammsZoomControl) and
// double-tap-and-drag on the scene (URammsWorldTapLayer) drive.
//
// The camera is the player's view target. It, or one of its components, implements
// IRammsCameraZoom; the component route is for a camera that is a Blueprint of its own, which a
// project adapts with a C++ component rather than by editing it (RammpUI's URammpOrbitCameraZoom,
// for the OrbitCamera template's BPI_Zoomable).
//
// Zoom is normalised: 0 is as far out as the camera goes, 1 as far in, whatever that means to it
// (a dolly, a field of view). URammsCameraZoomLibrary finds the camera and calls it.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/Interface.h"
#include "RammsCameraZoom.generated.h"

UINTERFACE(Blueprintable, BlueprintType, meta = (DisplayName = "Ramms Camera Zoom"))
class RAMMSUI_API URammsCameraZoom : public UInterface
{
	GENERATED_BODY()
};

class RAMMSUI_API IRammsCameraZoom
{
	GENERATED_BODY()

public:
	/** How far in the camera is: 0 all the way out, 1 all the way in. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Zoom")
	float GetCameraZoom() const;

	/** Zoom to Zoom (0 out .. 1 in), at once: the controls call this as a finger moves. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Zoom")
	void SetCameraZoom(float Zoom);

	/** Back to the camera's starting zoom. (UHT gives each of these an empty default: implement all three.) */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Zoom")
	void ResetCameraZoom();
};

UCLASS()
class RAMMSUI_API URammsCameraZoomLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * The zoomable camera in use: the first player's view target if it implements IRammsCameraZoom,
	 * else its first component that does. Null when there is none.
	 */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom", meta = (WorldContext = "WorldContextObject"))
	static UObject* FindCameraZoom(const UObject* WorldContextObject);

	/** Whether there is a camera to zoom (FindCameraZoom finds one). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zoom", meta = (WorldContext = "WorldContextObject"))
	static bool CanZoom(const UObject* WorldContextObject);

	/** The camera's zoom (0 out .. 1 in); false, and 0, when there is no camera to zoom. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zoom", meta = (WorldContext = "WorldContextObject"))
	static bool GetZoom(const UObject* WorldContextObject, float& Zoom);

	/** Zoom the camera (clamped to 0 .. 1); false when there is none. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zoom", meta = (WorldContext = "WorldContextObject"))
	static bool SetZoom(const UObject* WorldContextObject, float Zoom);

	/** Back to its starting zoom; false when there is none. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zoom", meta = (WorldContext = "WorldContextObject"))
	static bool ResetZoom(const UObject* WorldContextObject);
};
