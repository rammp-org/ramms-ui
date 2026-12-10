// RammsGuidanceZones.h
//
// Guidance zones: places in the 3D view an engine shows the user, to say "put the chair here" or
// "stop anywhere in here" -- relative to the chair, to the room's map, or to a detected object.
//
// WHERE THEY COME FROM. Two routes, the same JSON:
//
//   1. The engine's panel. A "zones" list in the panel JSON (RequestUserInput / UpdateUserInputPanel),
//      which the bridge relays to UpdatePanel word for word. The zones show while that panel is up:
//      every panel push replaces them, and a panel without "zones" (or no panel) clears them.
//   2. On their own. ARammsBridgeReceiver::UpdateGuidanceZones({"zones": [...]}), for a producer that
//      is not showing a panel. An empty list clears them. The two sets are drawn together.
//
// ONE ZONE (metres and degrees, ROS axes: X forward, Y left, Z up; every key optional but the shape's):
//
//   {
//     "zone_id": "dock",                       // stable id, for an engine to refer to it
//     "shape": "chair" | "area" | "box",       // default "area"
//     "frame": "robot" | "map" | "object",     // default "robot" (also "base_link")
//     "instance_id": "fridge_1",               // frame "object": the detected object it is relative to
//     "position_m": {"X": 1.2, "Y": 0.0, "Z": 0.0},
//     "yaw_deg": 90,                           // or "orientation": {"X","Y","Z","W"}
//     "size_m": {"X": 0.8, "Y": 0.6, "Z": 1.0},// FULL size; chair: the chair's footprint by default
//     "label": "Park here",                    // drawn as a 3D box's label is; none when absent
//     "state": "target" | "ok" | "warning" | "avoid",   // colour; default "target"
//     "tolerance_m": 0.10, "tolerance_deg": 10 // chair: within these of the target, drawn "ok"
//   }
//
// FRAMES. "robot" is the chair's own frame (base_link), which is the UI's world: the chair stays put
// and the room moves around it. "map" is the mapper's frame, placed by the robot's pose in the map
// that ARammsMapMesh receives, so a zone there stays fixed in the room as the chair drives; with no
// map actor or no pose yet it is the robot's frame. "object" is a detected object's 3D box: origin
// at its centre, axes its own (the box's orientation), so the zone follows the box as perception
// updates it; while no box of that instance_id is in the scene the zone is not drawn.
//
// SHAPES.
//   area   A rectangle on the floor, size_m X by Y, turned by the yaw. Height ignored.
//   box    An oriented box, size_m, at position_m, turned by the full orientation.
//   chair  Where the chair should end up: its footprint on the floor with its base_link at position_m,
//          turned by the yaw, and an arrowhead off its front edge for the way it should face. Drawn
//          "ok" while the chair is within tolerance_m and tolerance_deg of it, whatever "state" says.
// Floor shapes sit on the floor (robot frame z = 0), whatever the frame's height.
//
// Drawn with a line batch of its own (ULineBatchComponent), so Shipping builds draw them too.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RammsUserSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "RammsGuidanceZones.generated.h"

class ULineBatchComponent;
class UMaterialInterface;
class UProceduralMeshComponent;

UENUM(BlueprintType)
enum class ERammsZoneShape : uint8
{
	/** A rectangle on the floor. */
	Area,
	/** An oriented box. */
	Box,
	/** The chair's footprint where it should end up, with the way it should face. */
	ChairPose
};

UENUM(BlueprintType)
enum class ERammsZoneFrame : uint8
{
	/** The chair's own frame (base_link): the UI's world. */
	Robot,
	/** The mapper's frame, placed by the robot's pose in the map. */
	Map,
	/** A detected object's 3D box (instance_id): its centre and its axes. */
	Object
};

UENUM(BlueprintType)
enum class ERammsZoneState : uint8
{
	Target,
	Ok,
	Warning,
	Avoid
};

/** One guidance zone, as sent, converted to Unreal units and axes (still in its own frame). */
USTRUCT(BlueprintType)
struct RAMMSUI_API FRammsGuidanceZone
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FString ZoneId;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FString Label;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	ERammsZoneShape Shape = ERammsZoneShape::Area;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	ERammsZoneFrame Frame = ERammsZoneFrame::Robot;

	/** Frame Object: the detected object the zone is relative to. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FName InstanceId;

	/** In the frame, Unreal units (cm) and axes. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FVector Position = FVector::ZeroVector;

	/** In the frame, Unreal's axes. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FRotator Rotation = FRotator::ZeroRotator;

	/** Full size, cm. Zero where none was sent (a chair takes the chair's footprint). */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	FVector Size = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	ERammsZoneState State = ERammsZoneState::Target;

	/** Chair: how close (cm) and how square (degrees) to the target counts as there. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	float ToleranceCm = 10.0f;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Zones")
	float ToleranceDeg = 10.0f;
};

/** A zone's label, for URammsDetectionWorldLabels to draw with the 3D boxes' labels. */
struct FRammsGuidanceZoneLabel
{
	FString		 Key;
	FString		 Text;
	FVector		 WorldLocation = FVector::ZeroVector;
	FLinearColor Colour = FLinearColor::White;
};

/**
 * Draws the guidance zones, and keeps them. One per game world, spawned by
 * URammsGuidanceZonesSubsystem; place one in a level to set its look.
 */
UCLASS(meta = (DisplayName = "RAMMS Guidance Zones"))
class RAMMSUI_API ARammsGuidanceZones : public AActor
{
	GENERATED_BODY()

public:
	ARammsGuidanceZones();

	/** Read a "zones" list (a panel's, or {"zones": [...]}). False, and no zones, when it has none. */
	static bool ParseZones(const FString& Json, TArray<FRammsGuidanceZone>& OutZones);

	/** The zones in an engine panel: replaces the panel's zones (none when the panel has none). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zones")
	void SetPanelZonesJson(const FString& PanelJson);

	/** Zones sent on their own ({"zones": [...]}): replaces those; an empty list clears them. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Zones")
	void SetStandaloneZonesJson(const FString& ZonesJson);

	/** Every zone now: the panel's, then the standalone ones. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zones")
	TArray<FRammsGuidanceZone> GetZones() const;

	/** Whether the chair is within tolerance of the chair zone ZoneId (false for other shapes or none). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zones")
	bool IsChairInPosition(const FString& ZoneId) const;

	/** Where each zone is drawn now, for tests: false when it is not (no frame for it). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zones")
	bool GetZoneWorldTransform(const FString& ZoneId, FTransform& OutTransform) const;

	/** The labels of the zones drawn now, in the world. */
	void GetLabels(TArray<FRammsGuidanceZoneLabel>& OutLabels) const;

	static const TArray<TWeakObjectPtr<ARammsGuidanceZones>>& GetLive() { return Live; }

	// -- Look ----------------------------------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones")
	bool bDrawZones = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look")
	FColor TargetColour = FColor(64, 190, 255);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look")
	FColor OkColour = FColor(72, 220, 120);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look")
	FColor WarningColour = FColor(255, 190, 40);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look")
	FColor AvoidColour = FColor(255, 80, 70);

	/** Fill opacity, 0-1; a zone still to be reached pulses up to FillOpacity + PulseOpacity. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FillOpacity = 0.18f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PulseOpacity = 0.17f;

	/** Pulses a second. Zero holds it still. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look", meta = (ClampMin = "0.0"))
	float PulseRate = 0.8f;

	/** Outline thickness, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look", meta = (ClampMin = "0.0"))
	float LineThickness = 2.5f;

	/** How far above the floor floor shapes are drawn, cm: clear of the map's floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look", meta = (ClampMin = "0.0"))
	float FloorLift = 2.0f;

	/**
	 * Draw the outlines over whatever is in front of them, so a target hidden behind the chair or an
	 * object still shows where it is. Off by default: with the effects' walls and beams a zone shows
	 * round what hides it, and an outline drawn over the chair reads as in front of it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Look")
	bool bOutlinesThroughObjects = false;

	/**
	 * The chair's footprint, cm (length, width), for chair zones that send no size. The RAMMP Gen1
	 * robot model's base, less its arm: 120 by 71.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Chair")
	FVector2D ChairFootprintSize = FVector2D(120.0f, 71.0f);

	/** Where the footprint's centre is from base_link, cm (forward, right): the model's is 28 cm behind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Chair")
	FVector2D ChairFootprintOffset = FVector2D(-28.0f, 0.0f);

	// -- Effects: chair targets and areas drawn as a game's objective zone ----------------------------

	/**
	 * Take the style from the operator's Zone style setting (URammsUserSettings::ZoneStyle), read as
	 * it draws, so a change in the settings panel shows at once. Off: Style.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects")
	bool bFollowStyleSetting = true;

	/**
	 * How chair targets and areas are drawn when bFollowStyleSetting is off (box zones are drawn the
	 * same in all three):
	 *  - Classic: a flat fill that pulses, an outline and an arrowhead (Lines).
	 *  - Clean: a soft glow on the floor brightening to a solid outline with bright corners, dashed and
	 *    faint where the chair, an object or the map is in front of it; a low wall (CleanWallHeight);
	 *    a chair target's chevrons, still. Nothing moves.
	 *  - Vivid: as a game draws an objective zone. Clean's floor and outline with a soft halo, a light
	 *    wall fading upward with a beam up each corner, and until reached a breathing pulse, rings
	 *    rising up the wall and a chair target's chevrons lit in a wave the way to face.
	 * Once reached ("ok", or the chair within tolerance) a zone holds still.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (EditCondition = "!bFollowStyleSetting"))
	ERammsEffectStyle Style = ERammsEffectStyle::Clean;

	/** The style zones are drawn in now: the setting's, or Style. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Zones")
	ERammsEffectStyle GetEffectStyle() const
	{
		return bFollowStyleSetting ? URammsUserSettings::Get()->ZoneStyle : Style;
	}

	/** Clean's wall round chair targets and areas, cm: low, so the zone reads as a place on the floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0"))
	float CleanWallHeight = 15.0f;

	/** Translucent, unlit, vertex colour (RGB glow, A opacity): M_ZoneGlow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects")
	TObjectPtr<UMaterialInterface> EffectMaterial;

	/**
	 * For the outline where something is in front of it (the chair, an object, the map): translucent,
	 * no depth test, drawn only where the scene is nearer than the outline (M_ZoneGlowHidden). So the
	 * outline is solid where it can be seen and dashed and faint where it is hidden.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects")
	TObjectPtr<UMaterialInterface> HiddenMaterial;

	/** The outline's width on the floor, cm (a chair target's front edge is drawn half as wide again). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.5"))
	float OutlineWidth = 4.0f;

	/** Draw the hidden parts of the outline (dashed, HiddenOpacity). Off: hidden parts are just hidden. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects")
	bool bShowHiddenOutline = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float HiddenOpacity = 0.6f;

	/**
	 * How bright the effects are (the material's Intensity). Over 1 washes the colours towards white on
	 * a light scene; under 1 darkens them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0"))
	float EffectIntensity = 1.0f;

	/** The light wall's height round a chair target, and round an area, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0"))
	float ChairWallHeight = 70.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0"))
	float AreaWallHeight = 40.0f;

	/** The wall's opacity at the floor (it fades to nothing at the top). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float WallOpacity = 0.7f;

	/** Rings rising up the wall at once, and the seconds one takes to rise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0", ClampMax = "8"))
	int32 RingCount = 3;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.1"))
	float RingPeriod = 1.8f;

	/** Chevrons off a chair target's front, and the seconds a wave takes to run along them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0", ClampMax = "6"))
	int32 ChevronCount = 3;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Zones|Effects", meta = (ClampMin = "0.1"))
	float ChevronPeriod = 1.2f;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, Category = "RAMMS|Zones")
	TObjectPtr<ULineBatchComponent> Lines;

	/** The effects' mesh, rebuilt every tick. */
	UPROPERTY(VisibleAnywhere, Category = "RAMMS|Zones")
	TObjectPtr<UProceduralMeshComponent> Effects;

	/** EffectMaterial and HiddenMaterial with EffectIntensity applied. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> EffectInstance;

	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> HiddenInstance;

private:
	/** The zone's frame in the world, or false when it has none now (no box of its object). */
	bool ResolveFrame(const FRammsGuidanceZone& Zone, FTransform& OutFrame) const;
	/** The zone's own transform in the world: floor shapes flat on the floor, turned by their yaw only. */
	bool ResolveZone(const FRammsGuidanceZone& Zone, FTransform& OutZone) const;
	bool ChairWithin(const FRammsGuidanceZone& Zone, const FTransform& ZoneWorld) const;
	FColor ColourOf(ERammsZoneState State) const;
	void DrawZone(const FRammsGuidanceZone& Zone, const FTransform& ZoneWorld, double Time, struct FRammsGlowMesh& Mesh,
		struct FRammsGlowMesh& Hidden);
	/**
	 * A floor zone's effects (Clean or Vivid): floor glow, outline, corners, wall, rings, and chevrons for a
	 * chair target; and into Hidden, the outline again, dashed, for where it is behind something.
	 */
	void BuildEffects(struct FRammsGlowMesh& Mesh, struct FRammsGlowMesh& Hidden, const FTransform& Centre,
		const FVector2D& Size, const FColor& Base, bool bReached, bool bChair, double Time) const;
	void DrawFloorRect(const FTransform& Centre, const FVector2D& Size, const FColor& Fill, const FColor& Line);
	void DrawOutline(const FVector& Start, const FVector& End, const FColor& Colour, float Thickness);

	TArray<FRammsGuidanceZone> PanelZones;
	TArray<FRammsGuidanceZone> StandaloneZones;

	/** Missing frames already warned about, so a zone waiting for its object says so once. */
	mutable TSet<FString> Warned;

	static TArray<TWeakObjectPtr<ARammsGuidanceZones>> Live;
};

/**
 * Feeds the bridge's panels and standalone zones to the world's ARammsGuidanceZones, spawning one
 * when the level has none. Game and PIE worlds only.
 */
UCLASS()
class RAMMSUI_API URammsGuidanceZonesSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Zones")
	ARammsGuidanceZones* GetZonesActor() const { return Zones.Get(); }

private:
	UFUNCTION()
	void HandlePanelJson(const FString& PanelJson);

	UFUNCTION()
	void HandleZonesJson(const FString& ZonesJson);

	ARammsGuidanceZones* EnsureZones();

	TWeakObjectPtr<ARammsGuidanceZones> Zones;
};
