// RammsBridgeReceiver.cpp

#include "RammsBridgeReceiver.h"
#include "RammsBridgeSubsystem.h"

#include "AssetRegistry/AssetData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "IRemoteControlModule.h"
#include "RemoteControlEntity.h"
#include "RemoteControlPreset.h"

ARammsBridgeReceiver::ARammsBridgeReceiver()
{
	PrimaryActorTick.bCanEverTick = false;
}

URammsBridgeSubsystem* ARammsBridgeReceiver::GetBridge()
{
	return GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr;
}

FString ARammsBridgeReceiver::GetWorldLabel() const
{
	// PIE worlds show a UEDPIE_N_ prefix, which makes it easy to see which copy was called
	const UWorld* World = GetWorld();
	return World ? World->GetMapName() : TEXT("<no world>");
}

// ── Inbound ───────────────────────────────────────────────────────

void ARammsBridgeReceiver::UpdatePanel(const FString& PanelJSON)
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] UpdatePanel (%s): %s"), *GetWorldLabel(), *PanelJSON);

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->BroadcastPanelJson(PanelJSON);
	}
}

void ARammsBridgeReceiver::UpdateDetectedObjects(const FString& DetectedObjectsJSON)
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] UpdateDetectedObjects (%s): %s"), *GetWorldLabel(), *DetectedObjectsJSON);

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->BroadcastDetectedObjectsJson(DetectedObjectsJSON);
	}
}

void ARammsBridgeReceiver::UpdateGuidanceZones(const FString& ZonesJSON)
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] UpdateGuidanceZones (%s): %s"), *GetWorldLabel(), *ZonesJSON);

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->BroadcastGuidanceZonesJson(ZonesJSON);
	}
}

void ARammsBridgeReceiver::UpdateWorldState(const FString& WorldStateJSON)
{
	// Not in the current schema doc -- kept so the bridge doesn't error if it still calls it
	UE_LOG(LogTemp, Log, TEXT("[Bridge] UpdateWorldState (%s): %s"), *GetWorldLabel(), *WorldStateJSON);
}

void ARammsBridgeReceiver::OpenCameraFeed()
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] OpenCameraFeed (%s)"), *GetWorldLabel());

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->SetCameraFeedOpen(true);
	}
}

void ARammsBridgeReceiver::CloseCameraFeed()
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] CloseCameraFeed (%s)"), *GetWorldLabel());

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->SetCameraFeedOpen(false);
	}
}

// ── Outbound ──────────────────────────────────────────────────────

void ARammsBridgeReceiver::PollUIEvents(int32 SinceSequence, int32& LatestSequence, TArray<FString>& Events)
{
	LatestSequence = 0;
	Events.Reset();

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->GetEventsSince(SinceSequence, LatestSequence, Events);
	}
}

void ARammsBridgeReceiver::BeginPlay()
{
	Super::BeginPlay();

	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		UE_LOG(LogTemp, Log, TEXT("[Bridge] Receiver bound (%s)"), *GetWorldLabel());
		Bridge->OnUIEventsJsonChanged.AddUniqueDynamic(this, &ARammsBridgeReceiver::HandleUIEventsJsonChanged);
		UIEventsJson = Bridge->GetUIEventsJson();
	}
	KeepPresetsLoaded();
}

void ARammsBridgeReceiver::KeepPresetsLoaded()
{
	KeptPresets.Reset();
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("RemoteControl")))
	{
		return;
	}
	TArray<FAssetData> Assets;
	IRemoteControlModule::Get().GetPresetAssets(Assets, /*bIncludeTransient*/ false);

	TArray<URemoteControlPreset*> Loaded;
	for (const FAssetData& Asset : Assets)
	{
		URemoteControlPreset* Preset = Cast<URemoteControlPreset>(Asset.GetAsset());
		if (!Preset)
		{
			continue;
		}
		Loaded.Add(Preset);
		for (const TWeakPtr<FRemoteControlEntity>& Weak : Preset->GetExposedEntities<FRemoteControlEntity>())
		{
			const TSharedPtr<FRemoteControlEntity> Entity = Weak.Pin();
			if (Entity && Entity->GetBoundObjects().Contains(this))
			{
				KeptPresets.Add(Preset);
				break;
			}
		}
	}
	// Bindings that do not resolve here (a renamed level, PIE's copy of the editor's world) still
	// deserve their presets: a preset kept for nothing costs a little memory, a preset freed costs
	// every notification after it.
	const bool bAll = KeptPresets.IsEmpty();
	if (bAll)
	{
		KeptPresets.Append(Loaded);
	}
	FString Names;
	for (const URemoteControlPreset* Preset : KeptPresets)
	{
		Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Preset->GetName();
	}
	UE_LOG(LogTemp, Log, TEXT("[Bridge] Receiver keeps %d of %d Remote Control preset(s) loaded%s: %s"), KeptPresets.Num(), Loaded.Num(),
		bAll ? TEXT(" (none found binding it, so all of them)") : TEXT(""), *Names);
}

void ARammsBridgeReceiver::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (URammsBridgeSubsystem* Bridge = GetBridge())
	{
		Bridge->OnUIEventsJsonChanged.RemoveDynamic(this, &ARammsBridgeReceiver::HandleUIEventsJsonChanged);
	}
	KeptPresets.Reset();

	Super::EndPlay(EndPlayReason);
}

void ARammsBridgeReceiver::HandleUIEventsJsonChanged(const FString& NewUIEventsJson)
{
	UE_LOG(LogTemp, Log, TEXT("[Bridge] Receiver got events (%s)"), *GetWorldLabel());
	UIEventsJson = NewUIEventsJson;

	// A plain assignment doesn't raise a change event; this is what the preset subscription listens for
	URammsBridgeSubsystem::NotifyPropertyChanged(this, GET_MEMBER_NAME_CHECKED(ARammsBridgeReceiver, UIEventsJson));
}
