// RammsSettingsSubsystem.h
//
// Applies the operator's settings (URammsUserSettings) to the running world and owns the settings
// panel (URammsSettingsPanel).
//
// Applying is pushing each value to whatever already listens for it, rather than giving those
// things a dependency on this:
//   - projection method: the 3DProjectionEnabled / PlanarProjectionEnabled /
//     EllipsoidalProjectionEnabled custom UI events, the same ones WBP_VisualizationControls sends
//     and BP_MobileDisplay (PGM) and BP_CameraProjection (the plane and ellipsoid meshes) handle;
//   - 3D boxes: HideUnseenAfterSeconds and SetDimMarkersWhenStale on every
//     URammsDetectionWorldMarkers, and the visibility of every URammsDetectionWorldLabels;
//   - interface size: UUserInterfaceSettings::ApplicationScale, which the game viewport's DPI scale
//     is multiplied by every frame, so the whole UI resizes at once.
// Every value is also mirrored into URammsUISubsystem's property store under "Settings.<Name>", so a
// Blueprint can read one without knowing this class.
//
// The panel goes on the viewport with a Z-order above the HUD (W_RAMMS_UI and everything in it,
// including the engines' slide-in RAMMS_Panel), so a panel pushed while it is open slides in under
// it rather than over it.

#pragma once

#include "CoreMinimal.h"
#include "RammsUserSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "RammsSettingsSubsystem.generated.h"

class APlayerController;
class URammsSettingsPanel;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRammsSettingChanged, FName, SettingName);

UCLASS()
class RAMMSUI_API URammsSettingsSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static URammsSettingsSubsystem* Get(const UObject* WorldContextObject);

	// ── The panel ───────────────────────────────────────

	/** Show the settings panel over everything else. Does nothing if it is already open. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void OpenSettings();

	/** Close it (animated). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void CloseSettings();

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ToggleSettings();

	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	bool IsSettingsOpen() const;

	/** The open panel, or null. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsSettingsPanel* GetSettingsPanel() const { return Panel; }

	/** Viewport Z-order the panel goes on at: above the HUD, which is added at 0. */
	static constexpr int32 PanelZOrder = 500;

	// ── Changing a setting (saves it and applies it) ────

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetProjectionMethod(ERammsProjectionMethod Method);

	/** Seconds a 3D box stays after its object was last seen; negative: always. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDetectionBoxHoldSeconds(float Seconds);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetFadeAgingDetectionBoxes(bool bFade);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowDetectionLabels(bool bShow);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetInterfaceScale(float Scale);

	/** Every setting back to its default, saved and applied. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ResetToDefaults();

	/** Apply every setting to the world again (done on start; for anything spawned since). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ApplyAll();

	/** A setting changed (its property name on URammsUserSettings); None after a reset. */
	UPROPERTY(BlueprintAssignable, Category = "RAMMS|Settings")
	FOnRammsSettingChanged OnSettingsChanged;

	// ── UWorldSubsystem ─────────────────────────────────

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	/** For the panel: forget it once it has closed and left the viewport. */
	void NotifyPanelClosed(URammsSettingsPanel* ClosedPanel);

private:
	void ApplyProjection();
	void ApplyDetections();
	void ApplyDisplay();
	void MirrorToPropertyStore();
	void Changed(FName SettingName);

	APlayerController* FindPlayerController() const;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsPanel> Panel;

	FTimerHandle StartApplyTimer;
};
