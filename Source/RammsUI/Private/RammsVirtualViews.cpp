// RammsVirtualViews.cpp

#include "RammsVirtualViews.h"

#include "Components/ActorComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

UObject* URammsVirtualViewsLibrary::FindVirtualViews(const UObject* WorldContextObject)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		if (Actor->GetClass()->ImplementsInterface(URammsVirtualViews::StaticClass()))
		{
			return Actor;
		}
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (IsValid(Component) && Component->GetClass()->ImplementsInterface(URammsVirtualViews::StaticClass()))
			{
				return Component;
			}
		}
	}
	return nullptr;
}
