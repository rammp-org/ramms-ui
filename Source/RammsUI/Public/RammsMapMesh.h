// Copyright Epic Games, Inc. All Rights Reserved.

// RammsMapMesh.h
//
// The robot's 3D map, drawn as the mesh a mapper made of it: nvblox's surface, sent block by block
// over RMSS as MESH_BLOCKS messages (RammsStreamMeshBlocks.h) by rammp-ui-bridge's map streamer, or
// by `ramms-map send` from ramms-tools without the robot.
//
// WHAT IT KEEPS
// Every block it has been sent, by index. A block sent again replaces the one kept; a block with no
// vertices removes it. A message with "clear", or a new "epoch" (the mapper restarted), empties the
// map first. Nothing is ever forgotten otherwise: what the robot saw stays drawn until the mapper
// says it changed.
//
// HOW IT IS DRAWN
// Blocks are grouped into cubic chunks (ChunkSize, 2 m by default), one UDynamicMeshComponent each,
// so a change rebuilds only the chunks it touched. Messages are decoded and converted on a worker
// thread, in the order they came; chunks are rebuilt on workers too (at most MaxBuildsInFlight at a
// time) and moved into their components on the game thread. No collision: taps go through to the
// world, as with the depth sheet.
//
// WHERE IT IS
// The map's coordinates are ROS's (metres, right-handed, z up) in the map's frame ("odom"). They
// are converted to Unreal's (cm, y flipped). Flipping y turns the right-handed map left-handed, which
// is all the winding needs: the mapper's triangles keep their order, and their front (Unreal's
// (C - A) x (B - A), VectorUtil::Normal) is the side the mapper's normals point to, towards where the
// camera saw the surface from. The UI's world is the robot's
// (base_link): the map is placed by the inverse of the robot's pose in the map, which the sender
// sends as a pose message on the same channel. Until one comes, the map frame is the robot's. The
// actor's own transform is where base_link is in the level: leave it at the origin.
//
// NOT YET
// Fading chunks that have not changed for a while, clearing on demand, a height cut: each chunk
// keeps the time it last changed (GetChunkLastChange) for them.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Async/Future.h"
#include "RammsStreamMeshBlocks.h"
#include "RammsUserSettings.h"
#include "RammsMapMesh.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
struct FRammsStreamMessage;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

UCLASS(Blueprintable, meta = (DisplayName = "RAMMS Map Mesh"))
class RAMMSUI_API ARammsMapMesh : public AActor
{
	GENERATED_BODY()

public:
	ARammsMapMesh();

	// -- Source ------------------------------------------------------------------

	/** The RMSS channel the map comes on (RammsMeshBlocks::DefaultChannel, 200). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map", meta = (ClampMin = "0", ClampMax = "65535"))
	int32 Channel = RammsMeshBlocks::DefaultChannel;

	/** The map layer to draw ("layer" in the messages). Empty: any. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	FString Layer = TEXT("mesh");

	/** Place the map by the robot's pose in it (the pose messages). Off: the map's frame is the robot's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map")
	bool bFollowPose = true;

	/**
	 * The robot's frame, where this actor is: a pose is used only when its child_frame is this one (or
	 * not given) and its frame is the map's. Empty: any child_frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map")
	FString RobotFrame = TEXT("base_link");

	// -- Drawing -----------------------------------------------------------------

	/** The edge of a chunk: blocks are drawn in groups this size, one mesh each (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map", meta = (ClampMin = "20", UIMax = "1000", Units = "cm"))
	float ChunkSize = 200.0f;

	/** Chunk rebuilds running at once, at most. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map", meta = (ClampMin = "1", UIMax = "16"))
	int32 MaxBuildsInFlight = 4;

	/**
	 * The map's material. Empty: M_PGM_VertexColor, unlit, the mapper's colours as they are. A material
	 * of your own gets the colours as vertex colour (linear) and the mapper's normals.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * Draw both sides of every triangle. Off by default: only the side facing where the camera saw it
	 * from, so a wall seen from outside the room, or a ceiling from above, does not hide what is behind
	 * it. On: every surface from either side, for a view the map would otherwise be missing from, or to
	 * debug it. Settings > 3D view sets it (URammsSettingsSubsystem::SetMapTwoSided); change it at run
	 * time with SetTwoSided.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	bool bTwoSided = false;

	/**
	 * Draw the map. Off hides it but keeps it up to date: it still takes every message and builds every
	 * chunk, so it is current the moment it is shown again. Settings > 3D view sets it
	 * (URammsSettingsSubsystem::SetShowMap); change it at run time with SetShowMap.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	bool bShowMap = true;

	// -- Style -------------------------------------------------------------------

	/**
	 * How the map is coloured (Settings > 3D view > Map style, set through SetMapStyle):
	 *  - Colour: Material, or M_PGM_VertexColor, the mapper's colours as they are.
	 *  - Muted, Flat and Scan: StyleMaterial (M_MapStyle), its parameters set for each. Each chunk's
	 *    triangles carry their corners' barycentric coordinates in UV 0 for Scan's lines.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style")
	ERammsMapStyle Style = ERammsMapStyle::Colour;

	/** Muted: how much of the colour is kept, 0 to 1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ColourAmount = 0.3f;

	/** Unlit, the styles' look from vertex colour, normal, barycentrics and parameters: M_MapStyle. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style")
	TObjectPtr<UMaterialInterface> StyleMaterial;

	/**
	 * Muted also fades the map this much towards a quiet grey, lighter on the light background and
	 * darker on the dark one, so the boxes and zones over it stand out more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MutedFade = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor MutedFadeColour = FLinearColor(0.6f, 0.62f, 0.66f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor MutedFadeColourDark = FLinearColor(0.08f, 0.09f, 0.11f);

	/** Scan: how bright the triangles' lines are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0"))
	float ScanLinesBrightness = 0.7f;

	/** Flat: a hue in degrees for its colour, or negative for FlatColour / FlatColourDark (grey). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style", meta = (ClampMin = "-1.0", ClampMax = "360.0"))
	float FlatHue = -1.0f;

	/**
	 * Flat: how opaque the map is. Under 1 it is drawn with TranslucentStyleMaterial, so the boxes, zones
	 * and surfaces behind it show through (it writes no depth then, and draws before the other
	 * see-through things: its chunks' translucency sort priority is -1).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float FlatOpacity = 1.0f;

	/** M_MapStyle's see-through twin, with an Opacity parameter: M_MapStyleTranslucent. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Map|Style")
	TObjectPtr<UMaterialInterface> TranslucentStyleMaterial;

	/** Flat's colour for a hue (negative: grey), on the dark background or the light: what the map
	 *  draws before shading, and what the settings panel's swatch shows. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Map")
	FLinearColor GetFlatColour(float Hue, bool bDark) const;

	/** Flat with a hue: its saturation, and its brightness on the light and the dark background (HSV, linear). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FlatHueSaturation = 0.45f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FlatHueValue = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FlatHueValueDark = 0.3f;

	/** Flat's grey, on the light and the dark background. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor FlatColour = FLinearColor(0.42f, 0.46f, 0.52f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor FlatColourDark = FLinearColor(0.26f, 0.29f, 0.34f);

	/** Scan's surface and its lines (triangles, contours and the sweeping ring). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor ScanFillColour = FLinearColor(0.012f, 0.03f, 0.05f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style")
	FLinearColor ScanLineColour = FLinearColor(0.05f, 0.55f, 0.85f);

	/** Scan: how far the camera is before the triangles' lines start to fade, and over how far they go, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0"))
	float ScanLinesFadeStart = 250.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "1.0"))
	float ScanLinesFadeLength = 450.0f;

	/** Scan: the contours' spacing in height, cm (0: none), and the sweep's speed (cm/s) and period (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.0"))
	float ScanContourSpacing = 25.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "1.0"))
	float ScanSweepSpeed = 250.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Map|Style", meta = (ClampMin = "0.1"))
	float ScanSweepPeriod = 4.0f;

	/** Colour the map: the style, Muted's colour amount, Flat's hue (negative: grey) and opacity, and whether the background is dark. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Map")
	void SetMapStyle(ERammsMapStyle NewStyle, float NewColourAmount, float NewFlatHue, float NewFlatOpacity, bool bDarkBackground);

	/** The material the chunks are drawn with now. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Map")
	UMaterialInterface* GetLookMaterial() const;

	/** Draw both sides of every triangle, or only the front: on every chunk now and every chunk made later. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Map")
	void SetTwoSided(bool bEnable);

	/** Show the map, or hide it (it is still kept up to date while hidden). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Map")
	void SetShowMap(bool bShow);

	/**
	 * Where the map's frame is in the world (Unreal's units and axes): the transform that takes a point
	 * in the map's frame, converted as the map's vertices are (cm, y flipped), into the world. True once
	 * the robot's pose in the map has come; before that the map's frame is the robot's, and it is false.
	 */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Map")
	bool GetMapToWorld(FTransform& OutTransform) const;

	// -- What it has -------------------------------------------------------------

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	int32 BlockCount = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	int32 ChunkCount = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	int32 TriangleCount = 0;

	/** MESH_BLOCKS messages applied. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	int32 MessageCount = 0;

	/** The map's frame, block size and voxel size (m), from the last message. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	FString MapFrame;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	float BlockSize = 0.0f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	float VoxelSize = 0.0f;

	/** What went wrong last, if anything did. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Map")
	FString Status;

	/** When a chunk last changed (world time, s), or a negative number for no such chunk. For fading, later. */
	double GetChunkLastChange(const FIntVector& Chunk) const;

	// -- Conversion, public for the tests -----------------------------------------

	/**
	 * A block in Unreal's convention, in the map frame: cm, y flipped, linear colour, the triangles as
	 * the mapper wound them (see WHERE IT IS).
	 * Shared between the game thread and the build workers as TSharedPtr<const FBlock>, whose reference
	 * count is thread-safe: UE5's TSharedPtr defaults to ESPMode::ThreadSafe (SharedPointerFwd.h).
	 */
	struct FBlock
	{
		FIntVector		  Index = FIntVector::ZeroValue;
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector4f> Colors;
		TArray<uint16>	  Triangles;
		bool IsRemoval() const { return Positions.Num() == 0; }
	};

	/** Convert a decoded block (ROS, metres) to Unreal's convention. */
	static FBlock ConvertBlock(const FRammsMeshBlock& Block);

	/** The chunk a block belongs to: the chunk holding the block's centre. */
	static FIntVector ChunkOf(const FIntVector& BlockIndex, double BlockSizeMetres, double ChunkSizeCm);

	/** A pose in ROS's convention (metres) as an Unreal transform (cm). */
	static FTransform PoseToUnreal(const FVector3d& Position, const FQuat4d& Orientation);

	/** Build one chunk's mesh from its blocks. */
	static void BuildChunk(const TArray<TSharedPtr<const FBlock>>& Blocks, UE::Geometry::FDynamicMesh3& OutMesh);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	/** Where base_link is: the actor's root. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	TObjectPtr<USceneComponent> Root;

	/** The map frame, placed by the inverse of the robot's pose. Chunks hang from it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "RAMMS|Map")
	TObjectPtr<USceneComponent> MapRoot;

private:
	/** One MESH_BLOCKS message, decoded and converted on a worker. */
	/** One MESH_BLOCKS message, decoded and converted on a worker; or a pose, queued with them so both are
	 *  applied in the order they came (a pose is checked against the map frame of the updates before it). */
	struct FUpdate
	{
		FRammsMeshBlocksInfo			 Info;
		TArray<TSharedPtr<const FBlock>> Blocks;
		FString							 Error;
		TOptional<FRammsMapPose>		 Pose;
	};

	struct FChunk
	{
		TMap<FIntVector, TSharedPtr<const FBlock>> Blocks;
		/** Changed since its last build started: it is in DirtyChunks. */
		bool									   bDirty = false;
		bool									   bBuilding = false;
		/** The build of it running (FBuild::Serial), while bBuilding. */
		uint32									   BuildSerial = 0;
		double									   LastChange = 0.0;
		int32									   Triangles = 0;
	};

	struct FBuild
	{
		FIntVector									  Chunk;
		uint32										  Generation = 0;
		/** Which build of its chunk this is: a chunk removed and made again meanwhile has another. */
		uint32										  Serial = 0;
		TFuture<TSharedPtr<UE::Geometry::FDynamicMesh3>> Mesh;
	};

	void HandleMessage(int32 ConnectionId, const FRammsStreamMessage& Message);
	void ApplyUpdate(FUpdate& Update);
	void ApplyPose(const FRammsMapPose& Pose);
	void ClearMap(const TCHAR* Why);
	void StartBuilds();
	void FinishBuilds();
	UDynamicMeshComponent* MakeChunkComponent(const FIntVector& Chunk);
	void SetStatus(const FString& NewStatus);

	/** Updates being decoded, in the order they came: applied from the front as they finish. */
	TArray<TFuture<TSharedPtr<FUpdate>>> Pending;

	TMap<FIntVector, FChunk> Chunks;
	TArray<FBuild>			 Builds;

	/** Chunks waiting for a rebuild, oldest change first: one changing all the time cannot keep the rest waiting. */
	TArray<FIntVector> DirtyChunks;

	/** The last pose that came before the map's frame was known: used once it is. */
	TOptional<FRammsMapPose> EarlyPose;

	/** Bumped on every clear, so a build started before it is dropped. */
	uint32 Generation = 1;

	/** The last FBuild::Serial handed out. */
	uint32 LastBuildSerial = 0;

	bool  bHaveEpoch = false;
	bool  bHavePose = false;
	int64 Epoch = 0;

	FDelegateHandle MessageHandle;

	UPROPERTY(Transient)
	TMap<FIntVector, TObjectPtr<UDynamicMeshComponent>> ChunkComponents;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DefaultMaterial;

	/** StyleMaterial with the current style's parameters. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> StyleInstance;

	/** TranslucentStyleMaterial with the same parameters, for Flat under full opacity. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TranslucentInstance;

	/** Whether the look is the see-through one now. */
	bool IsSeeThrough() const;

	bool bDarkBackground = false;

	/** Set the style's parameters and put the look on every chunk. */
	void ApplyStyle();
};
