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
class UMaterialInterface;
class URammsStreamCameraBridge;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRammsDepthSheetToggled, bool, bEnabled);

/** One near object the depth sheet drew as a box: upright (its Z is world up), in world space. */
USTRUCT(BlueprintType)
struct RAMMSUI_API FRammsDepthObjectBox
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	FVector Center = FVector::ZeroVector;

	/** Half the box's size along its own X, Y and Z (cm). */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	FVector Extent = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	FRotator Rotation = FRotator::ZeroRotator;

	/** Depth samples it was fitted to. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	int32 SampleCount = 0;

	/** Median optical-axis depth of those samples (cm). */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	float Depth = 0.0f;

	/** How far the box was extended back past what the camera saw (cm): the guessed part. */
	UPROPERTY(BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	float GuessedDepth = 0.0f;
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
	 * filled-in part is a guess; its triangles are polygroup 1,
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

	/**
	 * Remember the background while the camera holds still: at each point of the image, the furthest
	 * surface seen there lately. Where something now stands in front of it, the remembered surface is
	 * drawn behind it -- what the camera really saw there, not a guess, and however wide the object is.
	 * Forgotten when the camera moves.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	bool bRememberBackground = true;

	/**
	 * How long something must stand nearer than the remembered background before it becomes the
	 * background itself (s): a chair put down for good. Shorter forgets sooner.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet", meta = (EditCondition = "bRememberBackground", ClampMin = "0.5", UIMax = "60", Units = "s"))
	float BackgroundForgetSeconds = 8.0f;

	// -- Objects as boxes ---------------------------------------------------------

	/**
	 * Draw each near object as an upright box instead of its triangles. The objects are the ones
	 * found for bFillBehindObjects (nearer than the background either side of them, narrower than
	 * FillMaxObjectWidth); each is split from its neighbours where depth jumps, then fitted with the
	 * tightest upright box over its samples. A camera sees only an object's front, so the box is
	 * extended back by a guess (BoxDepthGuess), never through the background behind it. Polygroup 3.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes")
	bool bDrawObjectsAsBoxes = true;

	/** Objects with fewer depth samples than this are drawn as triangles, not boxes: too little to fit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes", ClampMin = "3", UIMax = "64"))
	int32 MinBoxSamples = 8;

	/**
	 * The biggest block an object is drawn with (cm): the detail of the block look. An object larger than
	 * this is built from several blocks, each over the samples in one cell of a grid this size (fixed to the
	 * camera's levelled view, so blocks hold still while the camera does), all turned as the whole object is.
	 * Smaller follows an object's shape more closely; 0 draws each object as one box. Console:
	 * Ramms.DepthSheet.BlockSize <cm>.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes", ClampMin = "0", UIMin = "0", UIMax = "100", Units = "cm"))
	float BoxMaxSize = 15.0f;

	/**
	 * How deep to make a box the camera sees only the front of, as a fraction of its width: 1 makes
	 * its footprint square, 0 keeps only what was seen (MinBoxThickness). It never reaches past the
	 * background behind it. Not used when a side of the object is in view (seen from a corner): its
	 * depth is measured then.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes", ClampMin = "0", UIMax = "2"))
	float BoxDepthGuess = 1.0f;

	/** The thinnest a box is made along any axis (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes", ClampMin = "0.5", Units = "cm"))
	float MinBoxThickness = 5.0f;

	/**
	 * Reach a box down to the surface under it when that is at most this far below (cm). Where an object
	 * meets the floor its depth is the floor's, so its lowest part is never found as the object's. 0 keeps
	 * every box to what was found.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes", ClampMin = "0", UIMax = "50", Units = "cm"))
	float BoxSnapDown = 25.0f;

	/**
	 * Follow each box from one rebuild to the next: match it to the box of the last rebuild, smooth its
	 * size and place, keep it while something nearer hides it, and join the pieces it is cut into (a ball
	 * half behind a box comes back as two). Off: each rebuild's boxes stand alone.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bDrawObjectsAsBoxes"))
	bool bTrackBoxes = true;

	/** How long a box is kept while it is hidden behind something nearer or out of view (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bTrackBoxes", ClampMin = "0", UIMax = "30", Units = "s"))
	float BoxHoldSeconds = 10.0f;

	/** How long a box is kept once the camera sees through where it was: it has gone (s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bTrackBoxes", ClampMin = "0", UIMax = "2", Units = "s"))
	float BoxGoneSeconds = 0.4f;

	/** Smoothing of a box's size (s): about how long a change in size takes to show. 0 is none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bTrackBoxes", ClampMin = "0", UIMax = "2", Units = "s"))
	float BoxSizeSmoothing = 0.5f;

	/** Smoothing of a box's place and turn (s). Kept short, so a moving object is not left behind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet|Boxes", meta = (EditCondition = "bTrackBoxes", ClampMin = "0", UIMax = "1", Units = "s"))
	float BoxMoveSmoothing = 0.1f;

	/** The boxes of the last rebuild, in world space. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Depth Sheet|Boxes")
	const TArray<FRammsDepthObjectBox>& GetObjectBoxes() const { return ObjectBoxes; }

	// -- Look --------------------------------------------------------------------

	/**
	 * Your own material for the sheet, used while the camera image is off (bShowCameraImage, the
	 * settings menu's "Camera image on the 3D scene"). With the image on, or with this empty, the sheet
	 * draws with M_DepthSheetCamera: lit and two-sided, grey with the camera image over it. The sheet
	 * makes a dynamic instance of whichever it uses and sets, when present:
	 *   CameraTexture     (texture) the camera's colour image, as it arrives;
	 *   CameraImageAmount (scalar)  1 with the camera image on (bShowCameraImage), 0 with it off.
	 * UV channel 0 is where each vertex falls in the camera image (0..1), boxes included, so a
	 * material samples CameraTexture at TexCoord 0. Vertex colour is white, its alpha 1 where the
	 * camera saw the surface and 0 where it is a guess (filled in behind an object, a box face turned
	 * away), where the camera image shows something else; M_DepthSheetCamera leaves the image off there.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	TObjectPtr<UMaterialInterface> Material;

	/**
	 * Put the camera's colour image on the sheet and the boxes. The settings menu's "Camera image on
	 * the 3D scene" switch sets this on every sheet (URammsSettingsSubsystem).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|Depth Sheet")
	bool bShowCameraImage = true;

	UFUNCTION(BlueprintCallable, Category = "RAMMS|Depth Sheet")
	void SetShowCameraImage(bool bShow);

	/**
	 * Hide the camera projection (the "3D depth" mesh, or the image projected onto the world) while
	 * the sheet is on, so the only thing drawn from the camera is the sheet in its own material. The
	 * projections hidden come back when the sheet turns off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	bool bHideCameraProjection = true;

	/**
	 * The colour stream whose image goes on the mesh. Empty: the colour stream in the depth stream's
	 * group (the same camera), which is the one the depth is registered to.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	FString ColorStreamID;

	/** Draw both faces. On by default: the sheet is open, and its back shows from most places. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Depth Sheet")
	bool bTwoSided = true;

	// -- What it last did --------------------------------------------------------

	/** Triangles in the sheet now. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	int32 TriangleCount = 0;

	/** Boxes in the sheet now. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category = "RAMMS|Depth Sheet")
	int32 BoxCount = 0;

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

	/** A box followed from build to build (bTrackBoxes). */
	struct FTrackedBox
	{
		FVector Centre = FVector::ZeroVector;
		FVector Axes[3] = { FVector::ForwardVector, FVector::RightVector, FVector::UpVector };
		FVector Half = FVector::ZeroVector;
		float	Unseen = 0.0f; // seconds since it was last matched
		int32	Hits = 0;	   // builds it was matched in
		int32	SampleCount = 0;
		float	Depth = 0.0f;
		float	GuessedDepth = 0.0f;
		bool	bHidden = false; // drawn from memory this build: nothing of it was matched
	};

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
		bool			  bFillBehindObjects = true;
		float			  FillMaxObjectWidth = 0.35f;
		bool			  bDrawObjectsAsBoxes = true;
		int32			  MinBoxSamples = 8;
		float			  BoxDepthGuess = 1.0f;
		float			  MinBoxThickness = 5.0f;
		float			  BoxSnapDown = 25.0f;
		float			  BoxMaxSize = 0.0f; // 0: one box per object
		FQuat			  CameraRotation = FQuat::Identity; // world up, seen from the camera, is this's inverse applied to Z

		/** Seconds since the last build's frame. */
		float DeltaSeconds = 0.2f;

		/** The remembered background (bRememberBackground): empty for none, else Cols x Rows of the grid. */
		bool		  bRememberBackground = false;
		float		  BackgroundForgetSeconds = 8.0f;
		TArray<float> Background;	  // cm, <= 0 unknown
		TArray<float> BackgroundNear; // seconds each sample has been nearer than it

		/** Box tracking (bTrackBoxes), with the tracks of the last build in this camera's frame. */
		bool				 bTrackBoxes = false;
		float				 BoxHoldSeconds = 10.0f;
		float				 BoxGoneSeconds = 0.4f;
		float				 BoxSizeSmoothing = 0.5f;
		float				 BoxMoveSmoothing = 0.1f;
		TArray<FTrackedBox> Tracks;
	};

	/** What a build hands back besides the mesh: the boxes drawn, the tracks and the background, local. */
	struct FBuildState
	{
		TArray<FRammsDepthObjectBox> Boxes;
		TArray<FTrackedBox>			 Tracks;
		TArray<float>				 Background;
		TArray<float>				 BackgroundNear;
	};

	/**
	 * Build the sheet in the camera's Unreal-local frame (X along the view, Y right, Z up; cm). The
	 * boxes, if asked for, come back in that frame too.
	 */
	static void BuildSheet(const FBuildInput& Input, UE::Geometry::FDynamicMesh3& OutMesh, TArray<FRammsDepthObjectBox>* OutLocalBoxes = nullptr,
		FBuildState* OutState = nullptr);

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
	void SetStatus(const FString& NewStatus);
	void ApplyLook();

	/** Point the material's CameraTexture at the colour stream's newest texture, if it changed. */
	void UpdateCameraTexture(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth);

	bool   bEnabled = false;
	double NextBuildTime = 0.0;
	uint32 LastFrameCrc = 0;
	double LastBuildStart = 0.0;

	// Carried from build to build: the tracks (world space) and the remembered background, with the
	// camera pose it was seen from and the grid it covers.
	TArray<FTrackedBox> Tracks;
	float				 TracksBoxMaxSize = 0.0f; // the block size Tracks were built with
	TArray<float>		 Background;
	TArray<float>		 BackgroundNear;
	FTransform			 BackgroundPose;
	FIntPoint			 BackgroundGrid = FIntPoint::ZeroValue;
	bool   bHasLastFrame = false;

	TFuture<TSharedPtr<FBuildResult>> PendingBuild;
	bool							  bBuildInFlight = false;

	TWeakObjectPtr<URammsStreamCameraBridge> DepthBytesBridge;
	TWeakObjectPtr<UObject>					 CachedProvider;

	TArray<FRammsDepthObjectBox> ObjectBoxes;

	/** The dynamic instance of the material in use, for CameraTexture and CameraImageAmount. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> MaterialInstance;

	TWeakObjectPtr<UTexture> BoundCameraTexture;

	/** Hide the camera projections (bHideCameraProjection); with false, show the ones hidden again. */
	void HideCameraProjections(bool bHide);
	TArray<TWeakObjectPtr<class URammsCameraProjectorComponent>> HiddenProjectors;
	double NextProjectionCheckTime = 0.0;

	/** M_DepthSheetCamera: the look when Material is empty. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> DefaultMaterial;
};
