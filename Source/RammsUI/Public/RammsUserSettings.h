// RammsUserSettings.h
//
// What the operator chose in the settings panel (URammsSettingsPanel), kept per user in
// GameUserSettings.ini (Saved/Config/<Platform>), never in the project's config: a tablet keeps its
// operator's choices across restarts and updates, and a checkout's Config/ stays clean.
//
// This object only holds the values. URammsSettingsSubsystem applies them to the world (on start and
// on every change) and owns the panel; anything else that wants a value reads it here and listens to
// URammsSettingsSubsystem::OnSettingsChanged.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "RammsPointCloudTypes.h"
#include "RammsUserSettings.generated.h"

/** How the camera images are put into the 3D scene. */
UENUM(BlueprintType)
enum class ERammsProjectionMethod : uint8
{
	/** The depth camera's 3D reconstruction (PGM): images land on the shapes the robot measured. */
	Depth3D UMETA(DisplayName = "3D depth"),
	/** 2D images projected onto a half-ellipsoid dome around the robot. */
	Ellipsoid UMETA(DisplayName = "Ellipsoid"),
	/** 2D images projected onto a flat plane. */
	Plane UMETA(DisplayName = "Plane"),
	/** The depth camera's measurements as a point cloud: what 3D depth shows, as points rather than a
	 *  mesh, so nothing is stretched across a jump in depth. Switched on with the 3DProjectionEnabled
	 *  event, as 3D depth is, after the projection managers are set to draw points. */
	PointCloud UMETA(DisplayName = "Point cloud"),
	/** Kept so older settings still load: "3D depth" with bLegacyDepthView off is the splats now,
	 *  and a saved Splats becomes that (UpgradeDefaults). Not offered in the panel. */
	Splats UMETA(DisplayName = "Splats"),
};

/** How the camera overlay shows its image. */
UENUM(BlueprintType)
enum class ERammsCameraOverlayFit : uint8
{
	/** The image fills a square frame: the sides of a wide image are cut off. */
	Fill UMETA(DisplayName = "Fill"),
	/** The whole image, with no borders: the frame takes the image's shape, as wide as the overlay
	 *  (or, where that would be too tall, as large as fits). */
	Fit UMETA(DisplayName = "Fit"),
};

/**
 * How the 3D boxes and the guidance zones are drawn: the operator's choice, one for each
 * (URammsUserSettings::DetectionBoxStyle, ZoneStyle), so a style can be tuned or added for one
 * without the other.
 */
UENUM(BlueprintType)
enum class ERammsEffectStyle : uint8
{
	/** As before the effects: a translucent fill with a thin wire outline (zones: a flat fill that
	 *  pulses, its outline and an arrowhead). Drawn with a line batch. */
	Classic UMETA(DisplayName = "Classic"),
	/** Between the two: the effects' brackets, outlines, floor glow and the dashed outline where
	 *  something hides a zone, without the halos, beams, rings, sweeps or pulsing. Calm and easy to
	 *  read. */
	Clean UMETA(DisplayName = "Clean"),
	/** Everything: glowing brackets and halos, lock-on, a sweep, pinging ring and beam on the selected
	 *  box; zones with a light wall, corner beams, rising rings and running chevrons. */
	Vivid UMETA(DisplayName = "Vivid"),
};

/** How the robot's 3D map (ARammsMapMesh) is coloured. */
UENUM(BlueprintType)
enum class ERammsMapStyle : uint8
{
	/** The colours the mapper gave it, as they are. */
	Colour UMETA(DisplayName = "Colour"),
	/** The mapper's colours with most of their colour taken out (URammsUserSettings::MapColourAmount),
	 *  lightly shaded by the surfaces' facing, so the boxes and zones over it stand out. */
	Muted UMETA(DisplayName = "Muted"),
	/** One even colour, shaded by the surfaces' facing: the room's shape without the camera's colours. */
	Flat UMETA(DisplayName = "Flat"),
	/** Like a scan in a game: a dark, shaded surface with its triangles drawn as glowing lines (fading
	 *  with distance), height contours, and a ring sweeping out from the chair now and then. */
	Scan UMETA(DisplayName = "Scan"),
};

UCLASS(Config = GameUserSettings, BlueprintType)
class RAMMSUI_API URammsUserSettings : public UObject
{
	GENERATED_BODY()

public:
	URammsUserSettings();

	static URammsUserSettings* Get() { return GetMutableDefault<URammsUserSettings>(); }

	// ── Camera projection ───────────────────────────────

	/** Sent as the 3DProjectionEnabled / PlanarProjectionEnabled / EllipsoidalProjectionEnabled UI events. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection")
	ERammsProjectionMethod ProjectionMethod = ERammsProjectionMethod::Depth3D;

	/**
	 * How "3D depth" is drawn. Off (the default): splats, soft discs laid on each surface, with the
	 * camera's gaps filled and the last frames kept in the world. On: the legacy depth mesh, one
	 * triangle mesh stretched over the depth image.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection")
	bool bLegacyDepthView = false;

	/**
	 * Whether the operator has picked a projection method. Until they have, nothing is sent at start
	 * and the level keeps the method it starts with; the panel shows whichever is in use.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection")
	bool bProjectionChosen = false;

	// ── 3D depth (PGM) ──────────────────────────────────
	// Sent as the OnPGMStretchChanged / OnPGMMinDepthChanged / OnPGMMaxDepthChanged UI events, which
	// BP_MobileDisplayActor hands to its URammsCameraProjectionManager. Negative: not set, and the
	// scene keeps its own value (which the panel shows); the defaults below set all four.

	/**
	 * The longest edge, in cm, a triangle of the 3D depth mesh may have. Longer ones are dropped:
	 * they are the smears stretched across a jump in depth, such as an object's edge against what is
	 * behind it. Lower drops more of them and leaves more holes.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection", meta = (Units = "cm"))
	float PGMMaxEdgeStretchCM = 3.0f;

	/** Depth nearer than this (cm) is ignored by the 3D depth mesh. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection", meta = (Units = "cm"))
	float PGMMinDepthCM = 5.0f;

	/** Depth farther than this (cm) is ignored by the 3D depth mesh. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection", meta = (Units = "cm"))
	float PGMMaxDepthCM = 600.0f;

	/**
	 * The 3D depth mesh's detail: 1 a vertex on every depth pixel, 2 on every second in each
	 * direction (a quarter of the work), up to 4. Pushed straight onto the projection managers
	 * (SetDecimation). Negative: not set, and the scene keeps its own.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection")
	int32 PGMDecimation = 1;

	/**
	 * Let the 3D depth view (mesh or point cloud) cast shadows and show in reflections, ray tracing
	 * and indirect lighting. Off is faster: each of those draws it again.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection")
	bool bDepthViewLighting = false;

	// ── Point cloud ─────────────────────────────────────
	// Pushed straight onto the scene's URammsCameraProjectionManager (SetPointCloudStyle); the rest of
	// its FRammsPointCloudStyle (the solid colour, the height ramp) stays the scene's. The nearest and
	// farthest depth above apply to the point cloud too.

	/** Each point's width, in cm. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud", meta = (ClampMin = "0.1", Units = "cm"))
	float PointSizeCM = 0.75f;

	/** Which depth pixels get a point: 1 every one, 2 every second in each direction, and so on. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud", meta = (ClampMin = "1", ClampMax = "4"))
	int32 PointDecimation = 1;

	/** What colours the points. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud")
	ERammsPointColorMode PointColorMode = ERammsPointColorMode::Camera;

	/** Round points; off: square ones. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud")
	bool bRoundPoints = false;

	/**
	 * Points farther than this from the depth camera (cm) start to fade out, thinning until none are
	 * left PointFadeLengthCM beyond it. Negative: no fading.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud", meta = (Units = "cm"))
	float PointFadeStartCM = -1.0f;

	/** How far past PointFadeStartCM the points take to fade out entirely, in cm. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud", meta = (ClampMin = "1", Units = "cm"))
	float PointFadeLengthCM = 100.0f;

	/**
	 * How much points grow with their distance from the depth camera: 0 every point PointSizeCM wide,
	 * 1 in step with the distance (as the camera's pixels grow), 2 with its square; PointSizeCM is
	 * the width at 1 m (FRammsPointCloudStyle::DistanceScale).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Point Cloud", meta = (ClampMin = "0", UIMax = "2"))
	float PointSizeDistanceScale = 0.0f;

	// ── 3D detections ───────────────────────────────────

	/**
	 * How long a 3D box stays up after the robot last saw its object, in seconds. Negative: for as
	 * long as the robot reports the object (the behaviour before this setting). Needs the producer's
	 * time_since_detection_s; boxes without it are never removed for age.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Detections", meta = (UIMin = "-1", UIMax = "120", Units = "s"))
	float DetectionBoxHoldSeconds = -1.0f;

	/** Fade a 3D box as the time since its object was last seen grows. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Detections")
	bool bFadeAgingDetectionBoxes = true;

	/** Draw the name pill above each 3D box. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Detections")
	bool bShowDetectionLabels = true;

	// ── Display ─────────────────────────────────────────

	/**
	 * Multiplies the size of the whole interface (text, buttons, panels) on top of the DPI scale the
	 * screen size picks. 1 is the design size.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Display", meta = (ClampMin = "0.6", ClampMax = "2.0"))
	float InterfaceScale = 1.0f;

	/**
	 * A black background behind the 3D scene instead of the sky, for more contrast: the sky (a sky
	 * sphere, sky atmosphere or atmospheric fog), height fog and clouds are hidden. The chair, the map
	 * and the camera images stay lit as they are. URammsSettingsSubsystem::SetDarkBackground has what
	 * counts as the sky.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Display")
	bool bDarkBackground = false;

	/**
	 * How the 3D boxes (ARammsDetectionWorldMarker) and the guidance zones (ARammsGuidanceZones) are
	 * drawn. Read by each as it draws, so a change shows at once.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Display")
	ERammsEffectStyle DetectionBoxStyle = ERammsEffectStyle::Clean;

	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Display")
	ERammsEffectStyle ZoneStyle = ERammsEffectStyle::Clean;

	/** How the robot's 3D map is coloured (ARammsMapMesh): Colour, Muted, Flat or Scan. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|3D View")
	ERammsMapStyle MapStyle = ERammsMapStyle::Colour;

	/** How much of the map's colour Muted keeps, 0 (grey) to 1 (all of it). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|3D View", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MapColourAmount = 0.3f;

	/** The Flat map's colour: a hue in degrees (0 red, 120 green, 240 blue), or negative for grey. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|3D View", meta = (ClampMin = "-1.0", ClampMax = "360.0"))
	float MapFlatHue = -1.0f;

	/** How opaque the Flat map is: 1 solid; less shows what is behind its surfaces through them. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|3D View", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float MapFlatOpacity = 1.0f;

	// ── Selection ───────────────────────────────────────

	/**
	 * A tap that lands on nothing that takes it -- not a button, an object (a 3D box, a marker on a
	 * camera image, a POI) or a gesture, but the 3D view, a camera image or an overlay -- deselects:
	 * it sends an object_tapped event with an empty instance_id. See URammsWorldTapLayer.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection")
	bool bTapOffToDeselect = true;

	// ── Camera overlay ──────────────────────────────────

	/**
	 * The robot controls the camera overlay: a tap outside it doesn't close it, so only the robot
	 * (CloseCameraFeed) or the camera button does. Off: a tap outside closes it too. Either way the
	 * camera button opens and closes it. See URammsCameraOverlayLibrary.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera Overlay")
	bool bRobotControlsCameraOverlay = false;

	/** Fill (the square frame, as before) or Fit (the whole image; see URammsCameraOverlayPortal). */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera Overlay")
	ERammsCameraOverlayFit CameraOverlayFit = ERammsCameraOverlayFit::Fill;

	// ── 3D view camera ──────────────────────────────────

	/**
	 * How far in front of the wheelchair the 3D view's camera orbits, in cm. 0 leaves the orbit point
	 * where the project put it; more moves it ahead along the chair's forward direction, towards where
	 * the arm works, so a drag turns the view around what is in front of the chair; less than 0 moves
	 * it behind the chair. Read by the project's orbit camera (RammpUI: URammpOrbitPointComponent),
	 * which eases to it.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera", meta = (UIMin = "-200", UIMax = "200", Units = "cm"))
	float OrbitPointAheadCM = 0.0f;

	/**
	 * Turn the 3D view around its orbit point by itself, slowly and steadily: for demos and recordings,
	 * where a drag slow enough to watch turns the view in jumps. Read by the project's orbit camera
	 * (RammpUI: URammpOrbitPointComponent), which turns at TurntableDegreesPerSecond while it is on.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera")
	bool bTurntable = false;

	/** How fast the turntable turns the view, in degrees a second: 0.75 takes 8 minutes a turn. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera", meta = (ClampMin = "0.05", ClampMax = "90", Units = "deg"))
	float TurntableDegreesPerSecond = 0.75f;

	/**
	 * Put the camera's colour image on the 3D scene built from depth (the depth sheet and its boxes).
	 * Off leaves them their material's plain look.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera")
	bool bDepthSheetCameraImage = true;

	/** Draw the robot's 3D map (ARammsMapMesh). Off hides it; it is still kept up to date. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera")
	bool bShowMap = true;

	/**
	 * Draw both sides of the 3D map's surfaces. Off (the default) draws only the side facing where the
	 * camera saw each one from, so a wall seen from outside, or a ceiling from above, does not hide the
	 * view; on draws them from either side, for a view the map is missing from, or to debug it.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Camera")
	bool bMapTwoSided = false;

	// ── Projection surfaces ─────────────────────────────

	/**
	 * How far the ellipsoid projection reaches above its rim (its widest point), in cm: the height of
	 * its top half, where cameras that see above their own height (the fisheyes) are drawn. 0 leaves
	 * it a bowl, open at the top. Read by URammsProjectionDomeComponent, the ellipsoid's top half.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection", meta = (ClampMin = "0", UIMax = "400", Units = "cm"))
	float EllipsoidTopHeightCM = 100.0f;

	/**
	 * How wide the projection plane is, side to side, in cm (it is square, around the robot).
	 * URammsSettingsSubsystem sizes every static mesh tagged RammsProjectionPlane to it.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Projection", meta = (ClampMin = "100", UIMax = "3000", Units = "cm"))
	float PlaneSizeCM = 1000.0f;

	// ── Views ───────────────────────────────────────────

	/**
	 * A view button at the bottom left of the 3D scene, which opens a menu of the ready-made views
	 * around the chair (URammsViewControl). Shown while the world has views (IRammsVirtualViews).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Views")
	bool bShowViewButton = true;

	// ── Debugging ───────────────────────────────────────

	/**
	 * Mark where each camera's received transform puts it on the chair: its axes, its view and its
	 * name and position (URammsCameraPoseDebug). For checking the robot's camera extrinsics.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Debugging")
	bool bShowCameraPoses = false;

	// ── Robot arm ───────────────────────────────────────

	/**
	 * Two buttons at the bottom middle of the 3D scene, between the view and zoom buttons: one to home
	 * the arm and one to open or close the gripper (URammsArmButtons). A tap sends an arm_control
	 * event to the robot; the UI does not move the arm itself. Off by default.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Arm")
	bool bShowArmControls = false;

	// ── Zoom ────────────────────────────────────────────

	/**
	 * A zoom button at the bottom right of the 3D scene, which opens a zoom slider: zooming the
	 * camera without a pinch. Shown while the camera in use can zoom (IRammsCameraZoom).
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Zoom")
	bool bShowZoomButton = true;

	/**
	 * Double-tap and drag on the scene to zoom, with one finger: tap, touch again at once and slide
	 * down to zoom in or up to zoom out (as in map apps). See URammsWorldTapLayer.
	 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Settings|Zoom")
	bool bDoubleTapDragZoom = true;

	/**
	 * Which defaults the saved values were written under. An ini from before a change of defaults
	 * still holds the old ones (every value is written on save), so UpgradeDefaults moves any value
	 * still at an old default to the new one, once. 0: written before this was kept.
	 */
	UPROPERTY(Config)
	int32 DefaultsVersion = 0;

	/** The current defaults' version (DefaultsVersion). */
	static constexpr int32 CurrentDefaultsVersion = 3;

	/** Values still at an older version's default to the current one; true if any changed (not saved). */
	bool UpgradeDefaults();

	/** Write the values to GameUserSettings.ini now. */
	UFUNCTION(BlueprintCallable, Category = "Settings")
	void Save();

	/** Back to the defaults above (does not save or apply; URammsSettingsSubsystem::ResetToDefaults does). */
	void ResetToDefaults();

	/** The hold times the panel's slider steps through, in seconds; the last step means "always". */
	static const TArray<float>& GetHoldSteps();
	/** The steps of the Muted map's colour slider: how much colour it keeps, 0 to 1. */
	static const TArray<float>& GetMapColourSteps();
	/** The steps of the Flat map's colour slider: grey (-1), then hues every 15 degrees. */
	static const TArray<float>& GetMapFlatHueSteps();
	/** The steps of the Flat map's opacity slider: 10% to 100%. */
	static const TArray<float>& GetMapFlatOpacitySteps();

	/** The steps of the panel's 3D depth sliders, in cm. */
	static const TArray<float>& GetPGMStretchSteps();
	static const TArray<float>& GetPGMMinDepthSteps();
	static const TArray<float>& GetPGMMaxDepthSteps();

	/** The steps of the panel's point size slider, in cm. */
	static const TArray<float>& GetPointSizeSteps();

	/** The point fade's start distances, in cm; -1 (no fading) last. */
	static const TArray<float>& GetPointFadeStartSteps();

	/** The point fade's lengths, in cm. */
	static const TArray<float>& GetPointFadeLengthSteps();

	/** The point size's distance scales (PointSizeDistanceScale). */
	static const TArray<float>& GetPointDistanceScaleSteps();

	/** The steps of the panel's orbit point slider, in cm: behind the chair (negative) to ahead of it. */
	static const TArray<float>& GetOrbitPointAheadSteps();

	/** The steps of the panel's turntable speed slider, in degrees a second. */
	static const TArray<float>& GetTurntableSpeedSteps();

	/** The steps of the panel's ellipsoid top height slider, in cm. */
	static const TArray<float>& GetEllipsoidTopHeightSteps();

	/** The steps of the panel's plane size slider, in cm. */
	static const TArray<float>& GetPlaneSizeSteps();
};
