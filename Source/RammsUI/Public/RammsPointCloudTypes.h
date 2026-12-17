// RammsPointCloudTypes.h
//
// The point cloud's types: the depth view's style (mesh or points) and how the points look. Their
// own header so the settings (URammsUserSettings) can name them without the projector.

#pragma once

#include "CoreMinimal.h"
#include "RammsPointCloudTypes.generated.h"

/** How the 3D depth view draws what the depth camera measured. */
UENUM(BlueprintType)
enum class ERammsDepthRenderStyle : uint8
{
	/** A triangle mesh over the depth pixels (PGM), wrapped in the camera image. */
	Mesh UMETA(DisplayName = "Mesh"),
	/** One small point per sampled depth pixel, facing the viewer. Nothing is stretched across a
	 *  jump in depth, so there is no edge limit; the gaps between points show instead. */
	Points UMETA(DisplayName = "Point cloud"),
	/** The point cloud as soft splats, a live look-alike of Gaussian splatting: each sample a
	 *  Gaussian disc laid on the surface it was measured on, wide enough to overlap its neighbours,
	 *  drawn translucent so a surface reads as one soft skin. The point cloud's style applies. */
	Splats UMETA(DisplayName = "Splats"),
};

/** What colours a point cloud's points. */
UENUM(BlueprintType)
enum class ERammsPointColorMode : uint8
{
	/** The colour camera's pixel at the point. */
	Camera UMETA(DisplayName = "Camera image"),
	/** Distance from the depth camera, as a colour ramp (blue near, red far) over the depth range in use. */
	Distance UMETA(DisplayName = "Distance"),
	/** Height above the robot, as a colour ramp (blue low, red high) over HeightMinCM .. HeightMaxCM. */
	Height UMETA(DisplayName = "Height"),
	/** Every point in SolidColor. */
	Solid UMETA(DisplayName = "Solid colour"),
};

/** How a point cloud (ERammsDepthRenderStyle::Points) looks. */
USTRUCT(BlueprintType)
struct RAMMSUI_API FRammsPointCloudStyle
{
	GENERATED_BODY()

	/** Each point's width, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (ClampMin = "0.1", UIMin = "0.5", UIMax = "10", Units = "cm"))
	float SizeCM = 2.0f;

	/** The smallest a point is drawn on screen, in pixels, however far away it is: far points
	 *  would otherwise fall between pixels and flicker. 0: always SizeCM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (ClampMin = "0.0", UIMax = "8"))
	float MinPixels = 2.0f;

	/** Which depth pixels get a point: 1 every one, 2 every second in each direction (a quarter of
	 *  them), 4 every fourth, and so on. Lower is denser and costs more to draw. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (ClampMin = "1", UIMax = "8"))
	int32 Decimation = 2;

	/** What colours the points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud")
	ERammsPointColorMode ColorMode = ERammsPointColorMode::Camera;

	/** Round points; off: square ones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud")
	bool bRound = true;

	/** Points farther than this from the depth camera (cm) thin out, until none are left at
	 *  FadeEndCM. 0 or less: no fading. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (Units = "cm"))
	float FadeStartCM = 0.0f;

	/** Where the fade ends: no points from here on (cm from the depth camera). Must be past FadeStartCM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (Units = "cm"))
	float FadeEndCM = 0.0f;

	/** How much a point grows with its distance from the depth camera: its width is
	 *  SizeCM * (distance / ReferenceDistanceCM) ^ DistanceScale, so 0 not at all, 1 in step with
	 *  the distance (as the camera's pixels do), 2 with its square. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (ClampMin = "0.0", UIMax = "2"))
	float DistanceScale = 0.0f;

	/** The distance from the depth camera at which a point is SizeCM wide, whatever DistanceScale is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (ClampMin = "1.0", Units = "cm"))
	float ReferenceDistanceCM = 100.0f;

	/** Splats: each disc's width in sample spacings. 1 just touches its neighbours; 3 reaches 1.5
	 *  samples out, so overlapping discs blend into one surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Splats", meta = (ClampMin = "0.5", UIMin = "1", UIMax = "6"))
	float SplatOverlap = 4.0f;

	/** Splats: how fast a disc fades from its centre: opacity exp(-Sharpness * r^2), r 1 at its rim.
	 *  Higher is a smaller, harder core; lower is softer and more see-through. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Splats", meta = (ClampMin = "0.1", UIMin = "1", UIMax = "10"))
	float SplatSharpness = 2.5f;

	/** Splats: lay each disc on the surface (from its neighbouring samples), so a floor or wall is a
	 *  continuous skin seen from any side. Off: every disc faces the viewer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Splats")
	bool bSplatsFollowSurface = true;

	/** Gaps: how many depth frames a pixel keeps its last reading after the camera loses it, so
	 *  holes that flicker on and off stay filled. 0: no hold. Points and splats only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Gaps", meta = (ClampMin = "0", UIMax = "10"))
	int32 DepthHoldFrames = 3;

	/** Gaps: fill a pixel with no reading from its neighbours this many pixels around, where they
	 *  agree on one surface (not across an object's edge). 0: no fill. Points and splats only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Gaps", meta = (ClampMin = "0", ClampMax = "3"))
	int32 DepthFillRadius = 2;

	/** Splats: how many earlier depth frames stay drawn, fixed where they were in the world and
	 *  fading with age, under the live one: the gaps one frame leaves, the frames before often
	 *  fill. Moving things leave a short fading trail. 0: the live frame only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Splats", meta = (ClampMin = "0", ClampMax = "4"))
	int32 SplatHistoryFrames = 2;

	/** Splats: the opacity of the newest earlier frame (1 as the live one); older ones fade in
	 *  even steps towards 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud|Splats", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SplatHistoryOpacity = 0.6f;

	/** The colour for ERammsPointColorMode::Solid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud")
	FLinearColor SolidColor = FLinearColor(0.1f, 0.6f, 1.0f);

	/** The bottom of the height ramp (ERammsPointColorMode::Height): cm above the robot (the
	 *  projection manager's actor's origin). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (Units = "cm"))
	float HeightMinCM = 0.0f;

	/** The top of the height ramp (ERammsPointColorMode::Height): cm above the robot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Point Cloud", meta = (Units = "cm"))
	float HeightMaxCM = 200.0f;
};
