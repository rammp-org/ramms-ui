// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "RammsControlHUDSubsystem.generated.h"

class APlayerController;
class URammsControlSurfacePanel;
class URammsLayoutHost;
class URammsUIStyle;
class URammsSurfaceJoystick;
class URammsCameraCapturePanel;

/**
 * The single spawn path for the sim's UI. One per local player; when that
 * player gets a controller and a robot has registered a control surface (or
 * as soon as one does), it creates a URammsLayoutHost with the layout from
 * URammsControlHUDSettings, pools a URammsControlSurfacePanel and a
 * URammsSurfaceJoystick, and adds the host to the player's screen. Nothing
 * in a game mode or player controller has to know about it, so every
 * controller — the chair's, the MuJoCo test game mode's plain
 * APlayerController, the time-trial variant's — gets the same UI.
 */
UCLASS()
class RAMMSUI_API URammsControlHUDSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;

	/** The HUD subsystem of the first local player in WorldContextObject's world
	 *  (Blueprint / Python convenience; null when there is no local player). */
	UFUNCTION(BlueprintPure, Category = "Ramms|HUD", meta = (WorldContext = "WorldContextObject"))
	static URammsControlHUDSubsystem* Get(const UObject* WorldContextObject);

	/** Build (or rebuild) the HUD for the current player controller now. */
	UFUNCTION(BlueprintCallable, Category = "Ramms|HUD")
	bool SpawnHUD();

	UFUNCTION(BlueprintCallable, Category = "Ramms|HUD")
	void DestroyHUD();

	/** The camera capture panel, or null when it is not enabled. Exposed so a
	 *  Blueprint, a key binding or a test can drive its actions. */
	UFUNCTION(BlueprintPure, Category = "Ramms|HUD")
	URammsCameraCapturePanel* GetCameraCapturePanel() const { return CameraCapturePanel; }

	UFUNCTION(BlueprintPure, Category = "Ramms|HUD")
	URammsLayoutHost* GetHost() const { return Host; }

	UFUNCTION(BlueprintPure, Category = "Ramms|HUD")
	URammsControlSurfacePanel* GetSurfacePanel() const { return SurfacePanel; }

	UFUNCTION(BlueprintPure, Category = "Ramms|HUD")
	URammsSurfaceJoystick* GetJoystick() const { return Joystick; }

	/** Draw the HUD in Override instead of its own theme, until it is cleared (null), and build it again now.
	 *  The editor's theme tools use it to point out where a value shows (a copy with that value made loud).
	 *  A theme of the Classic look gets the Sim look over it, as the settings' own does. */
	UFUNCTION(BlueprintCallable, Category = "Ramms|HUD")
	void SetStyleOverride(URammsUIStyle* Override);

	UFUNCTION(BlueprintPure, Category = "Ramms|HUD")
	URammsUIStyle* GetStyleOverride() const { return StyleOverride; }

private:
	UFUNCTION()
	void OnRegistryChanged(UObject* Provider, bool bRegistered);
	/** URammsUISubsystem gave every live widget a new theme, the HUD's included. */
	UFUNCTION()
	void HandleThemeChanged(URammsUIStyle* NewStyle);

	void TrySpawn();

	/** Build the HUD again on the tab last picked. It is a new HUD: floating panels come back from their saved
	 *  places, groups and a held joystick start afresh. */
	void Rebuild();

#if WITH_EDITOR
	/** A theme was edited in the editor: the HUD built from it is built again, at most ten times a second,
	 *  so a value dragged in the theme's details panel shows on the HUD as it moves. */
	void HandleStyleEdited(URammsUIStyle* Edited);

	FDelegateHandle			   StyleEditedHandle;
	FTSTicker::FDelegateHandle RebuildTicker;
#endif

	UPROPERTY(Transient)
	TObjectPtr<URammsLayoutHost> Host;
	UPROPERTY(Transient)
	TObjectPtr<URammsControlSurfacePanel> SurfacePanel;
	UPROPERTY(Transient)
	TObjectPtr<URammsSurfaceJoystick> Joystick;
	UPROPERTY(Transient)
	TObjectPtr<URammsCameraCapturePanel> CameraCapturePanel;
	UPROPERTY(Transient)
	TObjectPtr<URammsUIStyle> StyleOverride;

	TWeakObjectPtr<APlayerController> PC;
	/** The theme the HUD was built from (the settings' Style, else the UI subsystem's theme), before any Sim
	 *  look was derived over it. */
	TWeakObjectPtr<URammsUIStyle> BuiltFrom;
	/** Rebuild is building the HUD again: SpawnHUD leaves the player's input mode alone. */
	bool				   bRebuilding = false;
	TWeakObjectPtr<UWorld> SubscribedWorld;
};
