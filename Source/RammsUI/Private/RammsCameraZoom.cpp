// RammsCameraZoom.cpp

#include "RammsCameraZoom.h"

#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"

UObject* URammsCameraZoomLibrary::FindCameraZoom(const UObject* WorldContextObject)
{
	const UWorld*			 World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	AActor*					 ViewTarget = PC ? PC->GetViewTarget() : nullptr;
	if (!ViewTarget)
	{
		return nullptr;
	}
	if (ViewTarget->Implements<URammsCameraZoom>())
	{
		return ViewTarget;
	}
	for (UActorComponent* Component : ViewTarget->GetComponents())
	{
		if (Component && Component->Implements<URammsCameraZoom>())
		{
			return Component;
		}
	}
	return nullptr;
}

bool URammsCameraZoomLibrary::CanZoom(const UObject* WorldContextObject)
{
	return FindCameraZoom(WorldContextObject) != nullptr;
}

bool URammsCameraZoomLibrary::GetZoom(const UObject* WorldContextObject, float& Zoom)
{
	Zoom = 0.0f;
	UObject* Camera = FindCameraZoom(WorldContextObject);
	if (!Camera)
	{
		return false;
	}
	Zoom = FMath::Clamp(IRammsCameraZoom::Execute_GetCameraZoom(Camera), 0.0f, 1.0f);
	return true;
}

bool URammsCameraZoomLibrary::SetZoom(const UObject* WorldContextObject, float Zoom)
{
	UObject* Camera = FindCameraZoom(WorldContextObject);
	if (!Camera)
	{
		return false;
	}
	IRammsCameraZoom::Execute_SetCameraZoom(Camera, FMath::Clamp(Zoom, 0.0f, 1.0f));
	return true;
}

bool URammsCameraZoomLibrary::ResetZoom(const UObject* WorldContextObject)
{
	UObject* Camera = FindCameraZoom(WorldContextObject);
	if (!Camera)
	{
		return false;
	}
	IRammsCameraZoom::Execute_ResetCameraZoom(Camera);
	return true;
}
