// RammsBridgeReceiver.h
//
// Placed once in the level and exposed through the RCP_RammsBridge Remote Control Preset.
// Holds no logic of its own: inbound calls forward to URammsBridgeSubsystem, and the
// outbound UIEventsJson property mirrors the subsystem so the preset subscription fires.
//
// Preset exposes:
//   Functions:  UpdatePanel, UpdateDetectedObjects, UpdateWorldState, OpenCameraFeed,
//               CloseCameraFeed, PollUIEvents, UpdateGuidanceZones
//   Property:   UIEventsJson
//
// It also keeps the presets that bind it loaded (KeptPresets). A preset references its actors,
// never the reverse, so in a package nothing else holds it: the bridge's preset.register loads it,
// and the next garbage collection (about a minute after launch) frees it, with the property watcher
// and the subscription's notifications. UI events then stop reaching the bridge.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RammsBridgeReceiver.generated.h"

class URammsBridgeSubsystem;
class URemoteControlPreset;

UCLASS()
class RAMMSUI_API ARammsBridgeReceiver : public AActor
{
	GENERATED_BODY()

public:
	ARammsBridgeReceiver();

	// ── Inbound (called by the bridge via Remote Control) ─────────────
	// Parameter names are the JSON keys the bridge sends in "Parameters". Do not rename
	// without telling the bridge author.

	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void UpdatePanel(const FString& PanelJSON);

	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void UpdateDetectedObjects(const FString& DetectedObjectsJSON);

	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void UpdateWorldState(const FString& WorldStateJSON);

	/**
	 * Guidance zones sent on their own: {"zones": [...]} (RammsGuidanceZones.h has the format). They
	 * replace the zones sent this way before; an empty list clears them. Zones in a panel's JSON come
	 * with UpdatePanel instead, and the two sets are drawn together.
	 */
	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void UpdateGuidanceZones(const FString& ZonesJSON);

	/** Asks the UI to show the camera feed. Takes no parameters. */
	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void OpenCameraFeed();

	/** Asks the UI to hide the camera feed. Takes no parameters. */
	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Inbound")
	void CloseCameraFeed();

	// ── Outbound (read by the bridge) ─────────────────────────────────

	/** {"latest_seq":N,"events":[...]}. Bridge subscribes to changes via the preset WebSocket. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ramms Bridge|Outbound")
	FString UIEventsJson;

	/** Polling fallback: returns every buffered event with seq > SinceSequence. */
	UFUNCTION(BlueprintCallable, Category = "Ramms Bridge|Outbound")
	void PollUIEvents(int32 SinceSequence, int32& LatestSequence, TArray<FString>& Events);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UFUNCTION()
	void HandleUIEventsJsonChanged(const FString& NewUIEventsJson);

	/** Load the presets that bind this receiver and hold them (KeptPresets), so garbage collection leaves them. */
	void KeepPresetsLoaded();

	/**
	 * The Remote Control presets that bind this receiver, held for as long as it is in play so they stay
	 * loaded (see the file comment). Every preset, if none of them can be found to bind it.
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<URemoteControlPreset>> KeptPresets;

	static URammsBridgeSubsystem* GetBridge();
	FString GetWorldLabel() const;
};
