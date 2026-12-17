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
//   - 3D depth (PGM) limits: the OnPGMStretchChanged / OnPGMMinDepthChanged / OnPGMMaxDepthChanged
//     events, which WBP_VisualizationControls sends too and BP_MobileDisplay hands to its
//     URammsCameraProjectionManager;
//   - 3D boxes: HideUnseenAfterSeconds and SetDimMarkersWhenStale on every
//     URammsDetectionWorldMarkers, and the visibility of every URammsDetectionWorldLabels;
//   - interface size: UUserInterfaceSettings::ApplicationScale, which the game viewport's DPI scale
//     is multiplied by every frame, so the whole UI resizes at once;
//   - the zoom button: a URammsZoomControl on the viewport, which this owns, like the panel.
//     Double-tap-and-drag zoom is read by URammsWorldTapLayer as it happens;
//   - the view button (URammsViewControl) and the camera positions marker (URammsCameraPoseDebug):
//     on the viewport the same way, while their settings are on.
// Every value is also mirrored into URammsUISubsystem's property store under "Settings.<Name>", so a
// Blueprint can read one without knowing this class.
//
// The panel goes on the viewport with a Z-order above the HUD (W_RAMMS_UI and everything in it,
// including the engines' slide-in RAMMS_Panel), so a panel pushed while it is open slides in under
// it rather than over it.

#pragma once

#include "CoreMinimal.h"
#include "RammsUIEventTypes.h"
#include "RammsUserSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "RammsSettingsSubsystem.generated.h"

class USceneComponent;
class APlayerController;
class URammsCameraProjectionManager;
class URammsSettingsPanel;
class URammsZoomControl;
class URammsViewControl;
class URammsArmButtons;
class URammsCameraPoseDebug;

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

	/** "3D depth" as the legacy depth mesh (on) or as splats (off, the default). */
	UFUNCTION(BlueprintCallable, Category = "Ramms|Settings")
	void SetLegacyDepthView(bool bLegacy);

	/** Seconds a 3D box stays after its object was last seen; negative: always. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDetectionBoxHoldSeconds(float Seconds);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetFadeAgingDetectionBoxes(bool bFade);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowDetectionLabels(bool bShow);

	/** The camera image on the 3D scene built from depth (every ARammsDepthSheet). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDepthSheetCameraImage(bool bShow);

	/** Show the robot's 3D map (every ARammsMapMesh), or hide it. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowMap(bool bShow);

	/** Draw both sides of the 3D map's surfaces, or only the side the camera saw. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetMapTwoSided(bool bTwoSided);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetInterfaceScale(float Scale);

	/**
	 * A black background behind the 3D scene (on), or the scene's own sky (off). Hidden while on, in
	 * the world this subsystem serves: what actors tagged RammsBackground and sky spheres (a class
	 * name with SkySphere or Sky_Sphere, as the engine's BP_Sky_Sphere) draw, and sky atmosphere,
	 * atmospheric fog, height fog and volumetric cloud components wherever they are. Components are
	 * hidden, never a light, so the scene stays lit; only what this hid is shown again.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDarkBackground(bool bDark);

	/** Tag an actor with this to have the dark background hide it (a backdrop of the project's own). */
	static const FName BackgroundTag;

	/** The 3D depth mesh's longest triangle edge, in cm. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPGMMaxEdgeStretch(float CM);

	/** Depth nearer than this (cm) is ignored by the 3D depth mesh. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPGMMinDepth(float CM);

	/** Depth farther than this (cm) is ignored by the 3D depth mesh. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPGMMaxDepth(float CM);

	/** The 3D depth mesh's detail: 1 (every depth pixel) to 4 (every fourth in each direction). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPGMDecimation(int32 Decimation);

	/** Let the 3D depth view cast shadows and show in reflections and indirect lighting. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDepthViewLighting(bool bEnable);

	/** The point cloud's point width, in cm. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointSize(float CM);

	/** Which depth pixels get a point: 1 every one, 2 every second in each direction, ... (1-4). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointDecimation(int32 Decimation);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointColorMode(ERammsPointColorMode Mode);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetRoundPoints(bool bRound);

	/** Where far points start to fade out, in cm from the depth camera; negative: no fading. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointFadeStart(float CM);

	/** How far past its start the point fade takes to leave no points, in cm. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointFadeLength(float CM);

	/** How much points grow with their distance from the depth camera: 0 not at all, 1 in step with it. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPointSizeDistanceScale(float Scale);

	/** How far in front of the wheelchair the 3D view's camera orbits, in cm; negative: behind it (-500 to 500). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetOrbitPointAhead(float CM);

	/** Turn the 3D view around its orbit point by itself (the turntable), or stop it. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetTurntable(bool bOn);

	/** How fast the turntable turns the view, in degrees a second. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetTurntableSpeed(float DegreesPerSecond);

	/** How far the ellipsoid projection reaches above its rim, in cm (0: a bowl, open at the top). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetEllipsoidTopHeight(float CM);

	/** How wide the projection plane is, side to side, in cm (every static mesh tagged ProjectionPlaneTag). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetPlaneSize(float CM);

	/** The component tag of a projection plane that the Plane size setting sizes. */
	static const FName ProjectionPlaneTag;

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowZoomButton(bool bShow);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowViewButton(bool bShow);

	/** Show the arm buttons (home the arm, open or close the gripper) at the bottom of the 3D scene. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowArmControls(bool bShow);

	/** Mark where each camera's received transform puts it (URammsCameraPoseDebug). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetShowCameraPoses(bool bShow);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDoubleTapDragZoom(bool bEnable);

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetTapOffToDeselect(bool bEnable);

	/** Whether the robot controls the camera overlay (a tap outside it doesn't close it). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetRobotControlsCameraOverlay(bool bEnable);

	/** Whether the camera overlay's image fills a square frame or is shown whole, the frame taking its shape. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetCameraOverlayFit(ERammsCameraOverlayFit Fit);

	/** How the 3D boxes are drawn: Classic, Clean or Vivid. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetDetectionBoxStyle(ERammsEffectStyle Style);

	/** How the guidance zones are drawn: Classic, Clean or Vivid. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetZoneStyle(ERammsEffectStyle Style);

	/** How the 3D map is coloured: Colour, Muted, Flat or Scan. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetMapStyle(ERammsMapStyle Style);

	/** How much colour the Muted map keeps, 0 to 1. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetMapColourAmount(float Amount);

	/** The Flat map's colour: a hue in degrees, or negative for grey. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetMapFlatHue(float Hue);

	/** How opaque the Flat map is, 0.1 to 1. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void SetMapFlatOpacity(float Opacity);

	/** Every setting back to its default, saved and applied. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ResetToDefaults();

	/** Apply every setting to the world again (done on start). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Settings")
	void ApplyAll();

	/** The projection method in use: the last one the level or anything else switched to, else the
	 *  operator's stored choice, else 3D depth (what Map_UI starts with). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	ERammsProjectionMethod GetProjectionInUse() const;

	/**
	 * The 3D depth limits in use, in cm: each the operator's if they set it, else the scene's own (its
	 * URammsCameraProjectionManager's), else that class's default.
	 */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	void GetPGMInUse(float& MaxEdgeStretchCM, float& MinDepthCM, float& MaxDepthCM) const;

	/** The 3D depth mesh's detail in use: the operator's if set, else the scene's (its projection
	 *  manager's Decimation), else that class's default. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	int32 GetPGMDecimationInUse() const;

	/** The zoom button, while it is on the viewport. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsZoomControl* GetZoomControl() const { return ZoomControl; }

	/** Viewport Z-order of the zoom button: above the HUD (0), below the panel. */
	static constexpr int32 ZoomControlZOrder = 100;

	/** The view button, while it is on the viewport. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsViewControl* GetViewControl() const { return ViewControl; }

	/** Viewport Z-order of the view button: as the zoom button's. */
	static constexpr int32 ViewControlZOrder = 100;

	/** The arm buttons, while they are on the viewport. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsArmButtons* GetArmButtons() const { return ArmButtons; }

	/** Viewport Z-order of the arm buttons: as the zoom button's. */
	static constexpr int32 ArmButtonsZOrder = 100;

	/** The camera positions marker, while it is on the viewport. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Settings")
	URammsCameraPoseDebug* GetCameraPoseDebug() const { return CameraPoseDebug; }

	/** Viewport Z-order of the camera positions' labels: over the HUD's scene, under its buttons. */
	static constexpr int32 CameraPoseDebugZOrder = 90;

	/**
	 * Apply the operator's settings to one object that started after they were applied: called by
	 * URammsDetectionWorldMarkers::BeginPlay and URammsDetectionWorldLabels::NativeConstruct. Only
	 * settings the operator moved off their defaults (or changed this session) are pushed, so a
	 * Blueprint's own values stand while the operator has not asked for anything else.
	 */
	void ApplyTo(class URammsDetectionWorldMarkers* Markers) const;
	void ApplyTo(class URammsDetectionWorldLabels* Labels) const;
	void ApplyTo(class ARammsDepthSheet* Sheet) const;
	void ApplyTo(class ARammsMapMesh* Map) const;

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
	/** Send the projection events: when the operator has chosen a method, or always if bForce. */
	void ApplyProjection(bool bForce = false);

	/** Put the map choices (shown, both sides) on every ARammsMapMesh in the world. */
	void ApplyMap();

	/** Send the 3D depth limits the operator set; after a reset, the scene's own ones back. */
	void ApplyPGM();

	/** Put the operator's 3D detail (or, after a reset, the scene's own) and the lighting choice on
	 *  every projection manager. */
	void ApplyDepthView();
	/** The depth view's style for "3D depth" in use: splats, or the legacy mesh (bLegacyDepthView). */
	void ApplyDepthViewStyle();

	/** Put the operator's point size, density, colour and shape on every projection manager. */
	void ApplyPointCloud();

	/** Set every projection manager in the world to draw its depth view as a mesh or as points. */
	void SetDepthRenderStyle(ERammsDepthRenderStyle Style);

	/** How the scene's projection manager draws its depth view (Mesh when there is none). */
	ERammsDepthRenderStyle GetDrawnDepthStyle() const;

	/** Put the zoom button on the viewport, or take it off, as the setting says. */
	void ApplyZoom();

	/** Put the view button on the viewport, or take it off, as the setting says. */
	void ApplyViewButton();

	/** Put the arm buttons on the viewport, or take them off, as the setting says. */
	void ApplyArmControls();

	/** Put the camera positions marker on the viewport, or take it off, as the setting says. */
	void ApplyCameraPoses();

	/** Size every ProjectionPlaneTag mesh in the world to the Plane size setting. */
	void ApplyPlaneSize();

	/** The scene's projection manager (the one drawing the 3D depth mesh, if several). */
	URammsCameraProjectionManager* FindProjectionManager() const;

	UFUNCTION()
	void HandleCustomUIEvent(const FRammsUIEvent& Event);

	/** Whether a setting should be pushed onto objects: off its default, or changed this session. */
	bool ShouldPush(FName SettingName, bool bIsDefault) const;
	void ApplyDetections();
	void ApplyDisplay();

	/** Hide the sky and fog for the dark background, or show again what this hid. */
	void ApplyBackground();

	/** What ApplyBackground hid (to show only those again). */
	TArray<TWeakObjectPtr<USceneComponent>> HiddenBackground;
	void MirrorToPropertyStore();
	void Changed(FName SettingName);

	APlayerController* FindPlayerController() const;

	UPROPERTY(Transient)
	TObjectPtr<URammsSettingsPanel> Panel;

	UPROPERTY(Transient)
	TObjectPtr<URammsZoomControl> ZoomControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsViewControl> ViewControl;

	UPROPERTY(Transient)
	TObjectPtr<URammsArmButtons> ArmButtons;

	UPROPERTY(Transient)
	TObjectPtr<URammsCameraPoseDebug> CameraPoseDebug;

	/** The scene's own 3D depth limits (stretch, min, max), taken before the first push: what a reset
	 *  puts back. */
	TOptional<FVector3f> PGMBaseline;

	/** The scene's own 3D detail (its manager's Decimation), taken before the first push. */
	TOptional<int32> PGMDecimationBaseline;

	FTimerHandle StartApplyTimer;

	/** The method the projection events last switched on, whoever sent them. */
	TOptional<ERammsProjectionMethod> ProjectionInUse;

	/** Settings changed this session (by name), which are pushed even when back at their default. */
	TSet<FName> Touched;

	/** Whether this world took a share of the interface size (see RammsSettings::ScaleWorlds). */
	bool bHoldsScale = false;
};
