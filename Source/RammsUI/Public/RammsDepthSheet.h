// RammsDepthSheet.h
//
// A first, single-frame reconstruction of what a depth camera sees: every few depth pixels are
// unprojected through the camera's intrinsics and pose and joined into a triangle sheet, rebuilt a
// few times a second. No fusion and no memory of earlier frames -- the sheet is the latest frame,
// nothing more -- which is the step before integrating frames into a volume (TSDF) and the part
// that one would build on.
//
// WHERE THE NUMBERS COME FROM
// The depth stream the bridge already sends over RMSS (default: the scene camera's depth,
// URammsCameraStreamSettings::SceneDataStreams, "camera/scene/depth"), with the intrinsics
// (fx, fy, cx, cy) and world pose the bridge puts in its metadata. The unprojection is
// URammsDetectionWorldMarkers::UnprojectToCameraLocal's, run per vertex, so the sheet lands where
// the projector and the depth-derived markers put the same pixels.
//
// HOW IT IS BUILT
// On the game thread, at UpdateRateHz: copy the newest depth bytes and the pose (a cheap CRC skips
// a frame that has not changed). On a worker thread: build an FDynamicMesh3 -- the mesh a
// UDynamicMesh holds and Geometry Script edits -- from a grid every SampleStride pixels, dropping
// samples with no return or out of range, and dropping every triangle that spans a depth jump
// (the edge between an object and what is behind it), which would otherwise be a curtain hanging
// from every silhouette. Back on the game thread the finished mesh is moved into the component.
// One build in flight at a time; a tick that finds one running waits for the next.
//
// The mesh is kept in the camera's frame and the component is placed at the camera's pose of the
// frame it came from, so a moving camera moves its sheet with it and no vertex is touched for it.
//
// ON AND OFF
// SetDepthSheetEnabled / ToggleDepthSheet on one actor; SetDepthSheetsEnabled / ToggleDepthSheets
// for a UI button with no actor at hand (spawns one if the level has none); and the console
// command `Ramms.DepthSheet [1|0|toggle]` for a key binding or the console. Off releases the depth
// bytes it asked the stream bridge for, so a hidden sheet costs nothing.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Async/Future.h"
#include "Interfaces/IRammsCameraProvider.h"
#include "RammsDepthSheet.generated.h"

class UDynamicMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class URammsStreamCameraBridge;
class UTexture2D;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRammsDepthSheetToggled, bool, bEnabled);

/** What colours the sheet, with its default material. */
UENUM(BlueprintType)
enum class ERammsDepthSheetColor : uint8
{
	/**
	 * The scene camera's image, as it was when the depth frame was taken (a copy made with each
	 * rebuild, so the picture stays on the geometry it was taken with). The filled-in background
	 * behind near objects is grey: the camera saw the object there, not the wall. Distance, when no
	 * colour stream is found.
	 */
	Camera UMETA(DisplayName = "Camera image"),
	/** Which way each surface faces, in the world: floor, walls and the sides of objects each their own colour. */
	Normal UMETA(DisplayName = "Surface direction"),
	/** Near (NearColor) to far (FarColor). */
	Distance UMETA(DisplayName = "Distance"),
};

UCLASS(Blueprintable, meta = (DisplayName = "RAMMS Depth Sheet"))
class RAMMSUI_API ARammsDepthSheet : public AActor
{
	GENERATED_BODY()

public:
	ARammsDepthSheet();

	// -- On and off --------------------------------------------------------------

	/** Show and update the sheet, or hide it and stop reading depth. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet")
	void SetDepthSheetEnabled(bool bEnable);

	/** Flip SetDepthSheetEnabled. Returns the new state. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet")
	bool ToggleDepthSheet();

	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet")
	bool IsDepthSheetEnabled() const { return bEnabled; }

	/**
	 * Every depth sheet in the world on or off: what a UI button or a key wants. Turning on with
	 * none in the level spawns one with the defaults. Returns how many sheets are now in that state.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet", meta = (WorldContext = "WorldContextObject"))
	static int32 SetDepthSheetsEnabled(const UObject* WorldContextObject, bool bEnable);

	/** Flip every sheet in the world, by the first one's state (on when there are none). Returns the new state. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet", meta = (WorldContext = "WorldContextObject"))
	static bool ToggleDepthSheets(const UObject* WorldContextObject);

	/** Whether any depth sheet in the world is on: for a toggle button's look. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet", meta = (WorldContext = "WorldContextObject"))
	static bool AreDepthSheetsEnabled(const UObject* WorldContextObject);

	/** Fires whenever SetDepthSheetEnabled changes the state. */
	UPROPERTY(BlueprintAssignable, Category = "RAMMS|Depth Sheet")
	FOnRammsDepthSheetToggled OnDepthSheetToggled;

	// -- Source ------------------------------------------------------------------

	/** Start on. Off by default: a sheet placed in the level waits for a button or key. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	bool bStartEnabled = false;

	/**
	 * The depth stream to read. Empty: the scene camera's depth stream from the camera stream
	 * settings ("camera/scene/depth" by default).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	FString DepthStreamID;

	/** Rebuilds a second, at most. Each rebuild replaces the whole mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "0.5", ClampMax = "30", UIMin = "1", UIMax = "15"))
	float UpdateRateHz = 5.0f;

	/**
	 * Use every Nth depth pixel in each direction. 4 on a 640x480 image is a 160x120 grid, about
	 * 38,000 triangles at most; 8 is a quarter of that.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "1", ClampMax = "32", UIMin = "2", UIMax = "16"))
	int32 SampleStride = 4;

	/** Depths nearer than this are ignored (cm): the robot's own body, lens noise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "0", Units = "cm"))
	float MinDepth = 20.0f;

	/** Depths further than this are ignored (cm): far returns are sparse and noisy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "1", Units = "cm"))
	float MaxDepth = 600.0f;

	/**
	 * Skip a triangle whose corners' depths differ by more than this fraction of the nearest one
	 * (plus MaxDepthJumpAbsolute). Depth error grows with range, so a relative limit keeps the far
	 * wall joined up while still cutting the edge between a near object and the wall behind it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "0", UIMax = "0.5"))
	float MaxDepthJumpRatio = 0.06f;

	/** A fixed allowance added to the jump limit (cm), for the steep slopes of a nearby floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (ClampMin = "0", Units = "cm"))
	float MaxDepthJumpAbsolute = 2.0f;

	// -- Behind near objects -----------------------------------------------------

	/**
	 * Fill in the background behind near objects instead of leaving a hole in their shape. The far
	 * surface (floor, wall) is carried on behind each object from the samples either side of it, as
	 * if it went on flat, and the object is drawn in front: two layers, far first, near on top. The
	 * filled-in part is a guess, and is drawn dimmer (FilledBrightness); its triangles are polygroup 1,
	 * the seen background's 0 and the objects' 2.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	bool bFillBehindObjects = true;

	/**
	 * The widest object filled behind, as a fraction of the image's width. Anything wider is taken
	 * for background itself (it is, from where the camera stands) and keeps its hole.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (EditCondition = "bFillBehindObjects", ClampMin = "0.02", ClampMax = "1", UIMax = "0.6"))
	float FillMaxObjectWidth = 0.35f;

	/** Colour scale of the filled-in background, with the default material. 1 draws it like the rest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (EditCondition = "bFillBehindObjects", ClampMin = "0", ClampMax = "1"))
	float FilledBrightness = 0.5f;

	// -- Look --------------------------------------------------------------------

	/**
	 * The sheet's material. Empty: M_DepthSheet, an unlit two-sided material that shows the vertex
	 * colours, with the vertices coloured by depth (NearColor to FarColor) so the shape reads with no
	 * lighting to speak of. The mesh also carries UVs (0..1 across the depth image), for a material
	 * that samples the camera image.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	TObjectPtr<UMaterialInterface> Material;

	/** What colours the sheet, with the default material (M_DepthSheet). SetColorMode changes it while it runs. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	ERammsDepthSheetColor ColorMode = ERammsDepthSheetColor::Camera;

	/**
	 * The colour stream for ColorMode Camera. Empty: the depth stream's colour sibling (same group),
	 * else the scene camera's colour stream from the camera stream settings.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	FString ColorStreamID;

	/** Change ColorMode; the next rebuild uses it. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet")
	void SetColorMode(ERammsDepthSheetColor NewMode);

	/** Every depth sheet's ColorMode: for a UI button or the console. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet", meta = (WorldContext = "WorldContextObject"))
	static void SetDepthSheetsColorMode(const UObject* WorldContextObject, ERammsDepthSheetColor NewMode);

	/** The colour stream ColorMode Camera reads (empty when there is none). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet")
	FString GetResolvedColorStreamID() const;

	/** Whether the last rebuild was textured with the camera image (ColorMode Camera and a colour frame to hand). */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	bool bLastBuildTextured = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	FLinearColor NearColor = FLinearColor(1.0f, 0.45f, 0.1f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	FLinearColor FarColor = FLinearColor(0.1f, 0.35f, 1.0f);

	/** Draw both faces. On by default: the sheet is open, and its back shows from most places. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	bool bTwoSided = true;

	// -- What it last did --------------------------------------------------------

	/** Triangles in the sheet now. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	int32 TriangleCount = 0;

	/** Rebuilds so far. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	int32 BuildCount = 0;

	/** Worker time of the last rebuild (ms). */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	float LastBuildMs = 0.0f;

	/** Why nothing is drawn, when nothing is; empty while it works. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	FString Status;

	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet")
	UDynamicMeshComponent* GetMeshComponent() const { return MeshComponent; }

	/** The stream this sheet reads: DepthStreamID, or the scene camera's depth stream. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet")
	FString GetResolvedDepthStreamID() const;

	/**
	 * Everything a build needs, copied off the game thread's data. Public so the build can be
	 * exercised directly, without a stream.
	 */
	struct FBuildInput
	{
		TArray<uint8>	  Depth;
		ERammsDepthFormat Format = ERammsDepthFormat::Unknown;
		int32			  Width = 0;
		int32			  Height = 0;
		FVector4		  Intrinsics = FVector4::Zero(); // fx, fy, cx, cy, for an image IntrinsicsSize wide
		FVector2D		  IntrinsicsSize = FVector2D::ZeroVector;
		int32			  Stride = 4;
		float			  MinDepth = 20.0f;
		float			  MaxDepth = 600.0f;
		float			  JumpRatio = 0.06f;
		float			  JumpAbsolute = 2.0f;
		FLinearColor	  NearColor = FLinearColor::White;
		FLinearColor	  FarColor = FLinearColor::White;
		bool			  bFillBehindObjects = true;
		float			  FillMaxObjectWidth = 0.35f;
		float			  FilledBrightness = 0.5f;

		/**
		 * Texture the sheet with a colour image: every vertex gets the UV of its point in that image,
		 * and alpha 1 where the image saw it (0 off the image, and on the filled-in background).
		 */
		bool bTextured = false;
		/** Project into the colour camera (its intrinsics, and the pose relative to the depth camera's). Off: the colour image is registered to the depth, and the depth UVs serve. */
		bool	   bProjectToColor = false;
		FVector4   ColorIntrinsics = FVector4::Zero();
		FVector2D  ColorSize = FVector2D::ZeroVector;
		FTransform DepthToColor = FTransform::Identity;
	};

	/** Build the sheet in the camera's Unreal-local frame (X along the view, Y right, Z up; cm). */
	static void BuildSheet(const FBuildInput& Input, UE::Geometry::FDynamicMesh3& OutMesh);

	/**
	 * Find the near objects in a grid of depths (cm, <= 0 for none) and fill in the background behind
	 * them: OutBack is Grid with those samples replaced, OutKind marks them 1.
	 */
	static void FillBehindObjects(
		const FBuildInput& Input, const TArray<float>& Grid, int32 Cols, int32 Rows, TArray<float>& OutBack, TArray<uint8>& OutKind);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	TObjectPtr<UDynamicMeshComponent> MeshComponent;

private:
	struct FBuildResult;

	/** Start a build from the newest frame, if there is one that has not been built. */
	void TryStartBuild();

	/** Move a finished build into the component. */
	void ApplyBuild(FBuildResult& Result);

	/** The provider that owns a stream, in this world. */
	IRammsCameraProvider* FindProvider(const FString& StreamID, UObject*& OutObject) const;

	/** The intrinsics and pose for a depth stream: its own, else its colour sibling's. */
	static bool FindGeometry(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth, FVector4& OutIntrinsics,
		FVector2D& OutSize, FTransform& OutPose);

	void RequestDepthBytes(UObject* ProviderObject);
	void ReleaseDepthBytes();

	/** Colour bytes, for ColorMode Camera: the stream bridge forwards them only while asked. */
	void RequestColorBytes(UObject* ProviderObject);
	void ReleaseColorBytes();

	/** The colour stream for ColorMode Camera, in this provider (empty if none). */
	FString FindColorStream(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth) const;

	/** Put this build's colour frame in CameraTexture (made or remade at its size and format). */
	void UploadCameraImage(FBuildResult& Result);

	/** The default material's parameters for ColorMode and the last build. */
	void UpdateLookParams();

	FString ResolvedColorStream;
	void SetStatus(const FString& NewStatus);
	void ApplyLook();

	bool   bEnabled = false;
	double NextBuildTime = 0.0;
	uint32 LastFrameCrc = 0;
	bool   bHasLastFrame = false;

	TFuture<TSharedPtr<FBuildResult>> PendingBuild;
	bool							  bBuildInFlight = false;

	TWeakObjectPtr<URammsStreamCameraBridge> DepthBytesBridge;
	TWeakObjectPtr<URammsStreamCameraBridge> ColorBytesBridge;
	TWeakObjectPtr<UObject>					 CachedProvider;

	/** The default material's instance: its CameraImage, TextureAmount and NormalAmount follow ColorMode. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> LookInstance;

	/** The colour frame of the sheet now shown. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> CameraTexture;

	/** M_DepthSheet: the look when Material is empty. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DefaultMaterial;
};
