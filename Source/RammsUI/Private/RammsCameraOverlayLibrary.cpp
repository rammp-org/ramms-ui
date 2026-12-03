// RammsCameraOverlayLibrary.cpp

#include "RammsCameraOverlayLibrary.h"

#include "Engine/Engine.h"
#include "RammsBridgeSubsystem.h"
#include "RammsUserSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsCameraOverlay, Log, All);

namespace
{
	URammsBridgeSubsystem* GetBridge()
	{
		return GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr;
	}
}

bool URammsCameraOverlayLibrary::IsCameraOverlayOpen()
{
	const URammsBridgeSubsystem* Bridge = GetBridge();
	return Bridge && Bridge->IsCameraFeedOpen();
}

void URammsCameraOverlayLibrary::ToggleCameraOverlay()
{
	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		const bool bOpen = !Bridge->IsCameraFeedOpen();
		UE_LOG(LogRammsCameraOverlay, Log, TEXT("Camera button: %s the camera overlay"), bOpen ? TEXT("opening") : TEXT("closing"));
		Bridge->SetCameraFeedOpenByUser(bOpen);
	}
}

void URammsCameraOverlayLibrary::OpenCameraOverlay()
{
	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->SetCameraFeedOpenByUser(true);
	}
}

bool URammsCameraOverlayLibrary::CanTapOutsideCloseCameraOverlay()
{
	return !URammsUserSettings::Get()->bRobotControlsCameraOverlay;
}

bool URammsCameraOverlayLibrary::CloseCameraOverlayOnTapOutside()
{
	URammsBridgeSubsystem* Bridge = GetBridge();
	if (!Bridge)
	{
		return false;
	}
	if (!CanTapOutsideCloseCameraOverlay())
	{
		UE_LOG(LogRammsCameraOverlay, Log, TEXT("Tap outside the camera overlay: kept open (the robot controls it)"));
		return false;
	}
	Bridge->SetCameraFeedOpenByUser(false);
	return true;
}
