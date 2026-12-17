// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Interfaces/IRammsCameraProvider.h"
#include "RammsPointCloudTypes.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RammsCameraProjectorComponent.generated.h"

class UDecalComponent;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTextureRenderTarget2D;

/**
 * Projects a single camera feed onto scene surfaces using a deferred decal
 * and/or a 3D Projective Grid Mesh (PGM). The PGM can instead be drawn as a
 * point cloud (DepthRenderStyle).
 *
 * Place this component at the camera's world pose (extrinsic).
 *
 * The component creates a UDecalComponent internally and drives a projection
 * material with the camera's intrinsic parameters.
 *
 * The image is projected through the camera's lens model (CameraModel, Distortion: a
 * pinhole, Brown-Conrady distortion or an equidistant fisheye), from the stream's metadata.
 *
 * The projection material should include RammsProjection.ush and expose these
 * material parameters:
 *   - CameraTexture  (Texture)    — the camera image
 *   - Intrinsics     (Vector)     — float4(fx, fy, cx, cy)
 *   - ImageSize      (Vector)     — float4(width, height, 0, 0)
 *   - CameraWorldPos (Vector)     — camera world position
 *   - CameraForward  (Vector)     — camera forward axis (world space)
 *   - CameraRight    (Vector)     — camera right axis (world space)
 *   - CameraUp       (Vector)     — camera up axis (world space)
 *   - FadeWidth      (Scalar)     — edge fade [0..0.5]
 *   - TargetStencil  (Scalar)     — stencil value for surface masking
 *   - CameraModel    (Scalar)     — ERammsCameraModel: 0 pinhole, 1 Brown-Conrady, 2 equidistant
 *   - Distortion     (Vector)     — Brown-Conrady (k1, k2, p1, p2); equidistant (k1, k2, k3, k4)
 *   - Distortion2    (Vector)     — Brown-Conrady (k3, k4, k5, k6)
 *   - LensLimit      (Scalar)     — where the lens model stops (GetLensLimit; 0 = no limit)
 */
UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent))
class RAMMSUI_API URammsCameraProjectorComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	URammsCameraProjectorComponent();

	// ── Configuration ──────────────────────────────────

	/** Base projection material (Deferred Decal, Translucent blend mode) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection")
	TObjectPtr<UMaterialInterface> ProjectionMaterial;

	/** Focal length X in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	float FocalLengthX = 500.0f;

	/** Focal length Y in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	float FocalLengthY = 500.0f;

	/** Principal point X in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	float PrincipalPointX = 320.0f;

	/** Principal point Y in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	float PrincipalPointY = 240.0f;

	/** Image width in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics", meta = (ClampMin = "1", UIMin = "1"))
	int32 ImageWidth = 640;

	/** Image height in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics", meta = (ClampMin = "1", UIMin = "1"))
	int32 ImageHeight = 480;

	/** The lens model the intrinsics are for (the stream's metadata intrinsics "distortion_model"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	ERammsCameraModel CameraModel = ERammsCameraModel::Pinhole;

	/**
	 * The lens model's coefficients in ROS order (the metadata intrinsics "d"): Brown-Conrady
	 * k1 k2 p1 p2 k3 [k4 k5 k6], equidistant k1 k2 k3 k4. Missing ones are zero.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection|Intrinsics")
	TArray<float> Distortion;

	/**
	 * Where the lens model stops: its first turn, where the distorted radius stops growing (and,
	 * for Brown-Conrady, before any pole of the rational term's denominator). Beyond it a lens
	 * polynomial turns back, and can rise again, which would draw the world outside the view onto
	 * the image a second time. Equidistant: the angle off the optical axis, radians (pi when the
	 * polynomial never turns). Brown-Conrady: r^2 of the undistorted pinhole point. Pinhole: 0, none.
	 */
	UFUNCTION(BlueprintPure, Category = "Projection|Intrinsics")
	float GetLensLimit() const;

	/**
	 * Apply the stream's calibration again if it is not the one this projector last took
	 * (intrinsics, lens or size): a stream re-registered in place tells no one, so the manager
	 * hands each frame's stream info here. Leaves the projector enabled or not. True if it changed.
	 */
	bool RefreshCalibration(const FRammsCameraStreamInfo& StreamInfo);

	/** Edge fade width in normalized UV space (0 = hard, 0.1 = 10% fade) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float FadeWidth = 0.05f;

	/** Maximum projection distance from camera position */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection", meta = (ClampMin = "1.0"))
	float MaxProjectionDistance = 5000.0f;

	/**
	 * Multiplier applied to the decal's internal size for frustum culling bounds.
	 * Increase if the decal disappears at oblique camera angles. The projection
	 * material masks to the correct frustum, so oversized bounds only affect
	 * culling conservatism.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection", meta = (ClampMin = "1.0", ClampMax = "1000.0"))
	float DecalBoundsInflation = 10.0f;

	/** Stencil value that target surfaces must have (set 0 to disable filtering) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection")
	int32 TargetStencilValue = 200;

	/**
	 * When true, automatically disables the stencil mask on Vulkan RHI.
	 * SceneTexture:CustomStencil reads in deferred decal materials are broken
	 * on Vulkan (UE-227727). The projection material's intrinsics-based frustum
	 * masking still constrains the decal correctly; only per-mesh stencil
	 * filtering is lost.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projection")
	bool bAutoDisableStencilOnVulkan = false;

	// ── PGM Configuration ──────────────────────────────

	/** Enable/disable Projective Grid Mesh (3D Point Cloud/Mesh) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM")
	bool bEnablePGM = false;

	/**
	 * When true, PGM runs entirely on the GPU via a WPO material.
	 * The depth texture is sampled in the vertex shader and deprojected
	 * using RammsPGM.ush — no CPU readback or per-frame mesh rebuild.
	 * When false, falls back to the legacy CPU path.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	bool bGPUAccelerated = true;

	/** Material used for PGM rendering.
	 *  GPU mode: must include RammsPGM.ush and use WPO for deprojection.
	 *  CPU mode: should use Vertex Color node for per-vertex colors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	TObjectPtr<UMaterialInterface> PGMMaterial;

	/** Maximum allowed edge length between vertices to form a face (in cm) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float MaxEdgeStretchCM = 50.0f;

	/** Multiplier to convert raw depth texture values to Centimeters */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float DepthScaleToCM = 1.0f;

	/** Minimum depth to consider valid (in cm) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float MinDepthCM = 10.0f;

	/** Maximum depth to consider valid (in cm) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float MaxDepthCM = 1000.0f;

	/** Decimation factor (1 = full res, 2 = half res, 4 = quarter res) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM", ClampMin = "1"))
	int32 Decimation = 4;

	/** Offset applied to RGB sampling due to sensor displacement (cm) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float SensorBaselineY = 0.0f;

	/** Sync threshold between RGB and Depth frames (milliseconds) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	float SyncThresholdMS = 100.0f;

	/** Enable custom depth/stencil rendering on the PGM mesh (for post-process effects) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	bool bPGMRenderCustomDepth = false;

	/** Custom stencil value written by the PGM mesh (0-255, used by post-process materials) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM && bPGMRenderCustomDepth", ClampMin = "0", ClampMax = "255", UIMin = "0", UIMax = "255"))
	int32 PGMCustomStencilValue = 1;

	/** Whether the depth view (PGM) is a mesh or a point cloud. A point cloud always takes the
	 *  GPU path, whatever bGPUAccelerated says. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM", meta = (EditCondition = "bEnablePGM"))
	ERammsDepthRenderStyle DepthRenderStyle = ERammsDepthRenderStyle::Mesh;

	/** Material for the point cloud: must include RammsPointCloud.ush (M_PointCloud does). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM|Point Cloud", meta = (EditCondition = "bEnablePGM"))
	TObjectPtr<UMaterialInterface> PointCloudMaterial;

	/** Material for splats (ERammsDepthRenderStyle::Splats): translucent, must include
	 *  RammsPointCloud.ush and use its splat functions (M_PointCloudSplat does). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM|Point Cloud", meta = (EditCondition = "bEnablePGM"))
	TObjectPtr<UMaterialInterface> SplatMaterial;

	/** Fills the depth image's gaps for points and splats (PointCloud.DepthHoldFrames,
	 *  DepthFillRadius), drawn into a render target each depth frame (M_DepthFill does). None: no fill. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM|Point Cloud", meta = (EditCondition = "bEnablePGM"))
	TObjectPtr<UMaterialInterface> DepthFillMaterial;

	/** Copies a texture texel for texel into a render target ("Source", "SourceSize";
	 *  M_TextureCopy does): how earlier splat frames keep their depth and colour. None: no history. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM|Point Cloud", meta = (EditCondition = "bEnablePGM"))
	TObjectPtr<UMaterialInterface> TextureCopyMaterial;

	/** How the point cloud looks. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM|Point Cloud", meta = (EditCondition = "bEnablePGM"))
	FRammsPointCloudStyle PointCloud;

	/** Let the depth view (mesh or point cloud) take part in the scene's lighting: cast shadows, and
	 *  show in ray tracing, reflection and sky captures and indirect / distance-field lighting. Off
	 *  (the default) is faster: every such pass would run the depth view's vertex shader again. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM")
	bool bDepthViewLighting = false;

	/** The ID of the corresponding depth stream */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PGM")
	FString DepthStreamID;

	// ── Blueprint API ──────────────────────────────────

	/** Set the camera texture to project */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetCameraTexture(UTexture* Texture);

	/** Set the depth texture for PGM generation */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetDepthTexture(UTexture* Texture, int64 Timestamp);

	/** Updated camera texture set with timestamp for sync */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetColorTexture(UTexture* Texture, int64 Timestamp);

	/** Set color texture with CPU-side raw data for PGM.
	 *  Accepts a non-owning view; the projector copies internally. */
	void SetColorTextureWithData(UTexture* Texture, int64 Timestamp,
		TConstArrayView<uint8> RawData, EPixelFormat Format, int32 Width, int32 Height);

	/** Set depth texture with CPU-side raw data for PGM.
	 *  Accepts a non-owning view; the projector copies internally. */
	void SetDepthTextureWithData(UTexture* Texture, int64 Timestamp,
		TConstArrayView<uint8> RawData, EPixelFormat Format, int32 Width, int32 Height);

	/** Populate intrinsics from a camera stream info struct */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetIntrinsicsFromStreamInfo(const FRammsCameraStreamInfo& StreamInfo);

	/** Move the projector to a new world pose (camera extrinsic) */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetCameraTransform(const FTransform& WorldTransform);

	/** Show or hide the projection */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void SetProjectionEnabled(bool bEnabled);

	UFUNCTION(BlueprintPure, Category = "Projection")
	bool IsProjectionEnabled() const { return bProjectionEnabled; }

	/** Enable or disable the PGM mesh at runtime */
	UFUNCTION(BlueprintCallable, Category = "PGM")
	void SetPGMEnabled(bool bEnabled);

	/** Draw the depth view as a mesh or as a point cloud (at runtime). */
	UFUNCTION(BlueprintCallable, Category = "PGM")
	void SetDepthRenderStyle(ERammsDepthRenderStyle Style);

	/** Turn the depth view's part in the scene's lighting on or off (at runtime); see bDepthViewLighting. */
	UFUNCTION(BlueprintCallable, Category = "PGM")
	void SetDepthViewLighting(bool bEnable);

	/** A new pose for the colour stream (its own extrinsic): the projector moves to it. */
	void SetColorStreamPose(const FTransform& WorldTransform);

	/** A new pose on the linked depth stream: the projector moves to it while the colour stream has
	 *  sent no pose of its own (some producers put the camera's pose on its depth frames only). */
	void SetDepthStreamPose(const FTransform& WorldTransform);

	/** Change how the point cloud looks (at runtime). */
	UFUNCTION(BlueprintCallable, Category = "PGM")
	void SetPointCloudStyle(const FRammsPointCloudStyle& Style);

	/** Set whether the PGM mesh renders to custom depth/stencil, and the stencil value (at runtime) */
	UFUNCTION(BlueprintCallable, Category = "PGM")
	void SetPGMCustomDepthStencil(bool bEnable, int32 StencilValue = 1);

	/** Force-refresh all material parameters (call after changing properties at runtime) */
	UFUNCTION(BlueprintCallable, Category = "Projection")
	void RefreshMaterialParameters();

	/** Apply depth-format scaling derived from a linked depth stream's info.
	 *  Call this when associating a depth stream with this projector so that
	 *  DepthScaleToCM is configured correctly for the depth encoding. */
	void ApplyDepthStreamFormat(const FRammsCameraStreamInfo& DepthStreamInfo);

protected:
	virtual void BeginPlay() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	UPROPERTY()
	TObjectPtr<UDecalComponent> DecalComponent;

	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<UMaterialInstanceDynamic> MaterialInstance;

	/** Dynamic material instance for the PGM mesh (created from PGMMaterial) */
	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<UMaterialInstanceDynamic> PGMMaterialInstance;

	UPROPERTY()
	TObjectPtr<UProceduralMeshComponent> ProcMeshComponent;

private:
	void EnsureDecalCreated();
	void EnsurePGMCreated();
	void UpdateDecalSize();
	void UpdateMaterialParameters();
	void UpdateCameraTransformParameters();

	/** Returns TargetStencilValue, or 0 if stencil is auto-disabled on the current RHI. */
	int32 GetEffectiveStencilValue() const;

	// CPU PGM path (legacy fallback)
	void UpdatePGM_CPU();

	// GPU PGM path
	void BuildPGMGrid(int32 GridW, int32 GridH, int32 Stride, int32 DepthW, int32 DepthH);

	/** The depth view's lighting flags (bDepthViewLighting) and scene-capture hiding, on the mesh. */
	void ApplyDepthViewFlags();

	/** Where the colour stream sent no intrinsics or pose, take the linked depth stream's (scaled to
	 *  the colour image): producers that put them on the depth frames only. */
	void ApplyCalibrationFromDepth();
	/** The point-cloud mesh: four vertices per point (UV0 the depth pixel's centre, UV1 the quad corner). */
	void BuildPointGrid(int32 GridW, int32 GridH, int32 Stride, int32 DepthW, int32 DepthH);
	/** Points or splats: both are drawn from the point grid. */
	bool IsPointCloud() const { return DepthRenderStyle == ERammsDepthRenderStyle::Points || DepthRenderStyle == ERammsDepthRenderStyle::Splats; }
	/** Whether the depth view is drawn on the GPU (no CPU readback): the GPU mesh, and the point cloud always. */
	bool UsesGPUPath() const { return bGPUAccelerated || IsPointCloud(); }
	UMaterialInterface* GetDepthViewMaterial() const
	{
		return DepthRenderStyle == ERammsDepthRenderStyle::Splats ? SplatMaterial.Get() : (IsPointCloud() ? PointCloudMaterial.Get() : PGMMaterial.Get());
	}
	void UpdatePGM_GPU();
	void UpdatePGMMaterialParams();

	void MaybeUpdatePGM();

	/** GPU readback fallback: extract pixel data from a texture when no raw data was provided. */
	bool TryReadTextureToRawData(UTexture* Texture,
		TArray<uint8>& OutRawData, EPixelFormat& OutFormat,
		int32& OutWidth, int32& OutHeight);

	// State trackers
	bool				 bProjectionEnabled = true;
	TObjectPtr<UTexture> CurrentColorTexture;
	TObjectPtr<UTexture> CurrentDepthTexture;

	/** The depth with its gaps filled, held one frame to the next: two targets, drawn in turn. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> DepthFillTargets[2];
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DepthFillInstance;
	int32 DepthFillIndex = 0;

	/** The depth texture's raw value to cm factor's first part: 65535 for uint16, else 1. */
	float GetDepthUnnormalize() const;

	/** Source with its gaps filled, or Source when filling is off or not possible. */
	UTexture* FillDepthGaps(UTexture* Source);

	/** Earlier splat frames (PointCloud.SplatHistoryFrames), a ring of SplatHistoryFrames + 1 slots:
	 *  the newest holds a copy of the live frame and is not drawn (the depth view's mesh draws it),
	 *  the rest are drawn where the camera was, fading with age. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> HistoryMeshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextureRenderTarget2D>> HistoryDepth;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextureRenderTarget2D>> HistoryColor;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> HistoryInstances;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CopyDepthInstance;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CopyColorInstance;
	TArray<int32> HistoryGrid;	// the GridVersion each slot's mesh copies; 0: empty
	int32		  HistoryHead = 0;
	int64		  LastHistoryDepthTimestamp = 0;
	int32		  GridVersion = 0;
	void UpdateSplatHistory();
	void HideSplatHistory();
	bool CopyToTarget(UMaterialInstanceDynamic*& Copier, UTexture* Source, TObjectPtr<UTextureRenderTarget2D>& Target,
		int32 Width, int32 Height, ETextureRenderTargetFormat Format);
	int64				 LastColorTimestamp = 0;
	int64				 LastDepthTimestamp = 0;
	int64				 LastPGMTimestamp = 0;

	// GPU PGM grid state — grid is rebuilt only when these change
	int32 LastGridDecimation = 0;
	int32 LastGridDepthW = 0;
	int32 LastGridDepthH = 0;
	ERammsDepthRenderStyle LastGridStyle = ERammsDepthRenderStyle::Mesh;
	// The depth size the grid was built for: the point grid's UVs are pixel centres of it, so a new
	// size rebuilds it even when the decimated grid comes out the same size.
	int32 LastGridSourceW = 0;
	int32 LastGridSourceH = 0;

	// What the streams sent: the colour stream's own intrinsics / pose, and the linked depth
	// stream's, used where the colour stream has none (ApplyCalibrationFromDepth).
	bool		  bColorHasIntrinsics = false;
	// The stream calibration SetIntrinsicsFromStreamInfo last applied, for RefreshCalibration.
	TArray<float>	  AppliedIntrinsics;
	ERammsCameraModel AppliedCameraModel = ERammsCameraModel::Pinhole;
	TArray<float>	  AppliedDistortion;
	FIntPoint		  AppliedSize = FIntPoint::ZeroValue;
	bool			  bCalibrationApplied = false;
	bool		  bColorHasExtrinsic = false;
	TArray<float> DepthStreamIntrinsics;
	int32		  DepthStreamInfoWidth = 0;
	int32		  DepthStreamInfoHeight = 0;
	bool		  bDepthHasExtrinsic = false;
	FTransform	  DepthStreamExtrinsic;

	// CPU-side raw frame data for PGM (legacy CPU path only)
	TArray<uint8> ColorRawData;
	EPixelFormat  ColorPixelFormat = PF_Unknown;
	int32		  ColorFrameWidth = 0;
	int32		  ColorFrameHeight = 0;

	TArray<uint8> DepthRawData;
	EPixelFormat  DepthPixelFormat = PF_Unknown;
	int32		  DepthFrameWidth = 0;
	int32		  DepthFrameHeight = 0;

	/** Detected depth encoding format (auto-set from stream info) */
	ERammsDepthFormat DetectedDepthFormat = ERammsDepthFormat::Unknown;
};
