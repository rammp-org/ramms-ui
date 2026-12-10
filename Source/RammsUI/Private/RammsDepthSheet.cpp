// RammsDepthSheet.cpp

#include "RammsDepthSheet.h"

#include "Async/Async.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Crc.h"
#include "UObject/ConstructorHelpers.h"
#include "RammsCameraProjectorComponent.h"
#include "RammsCameraStreamSettings.h"
#include "UObject/UObjectIterator.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsSettingsSubsystem.h"
#include "RammsStreamCameraBridge.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsDepthSheet, Log, All);

using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FIndex3i;

struct ARammsDepthSheet::FBuildResult
{
	FDynamicMesh3 Mesh;
	FTransform	  Pose;
	double		  BuildMs = 0.0;
	TArray<FRammsDepthObjectBox> Boxes; // in the camera's frame until applied
	ARammsDepthSheet::FBuildState State;
	FIntPoint Grid = FIntPoint::ZeroValue;
	float	  BoxMaxSize = 0.0f; // the block size the tracks were built with
};

namespace RammsDepthSheet
{
	static int32 BytesPerPixel(ERammsDepthFormat Format)
	{
		return Format == ERammsDepthFormat::Float32CM ? 4 : (Format == ERammsDepthFormat::Uint16MM ? 2 : 0);
	}

	/** One depth sample in cm, or a negative number for no return. As RammsDetectionWorldMarkers reads it. */
	static float SampleCM(const uint8* Data, int32 Index, ERammsDepthFormat Format)
	{
		if (Format == ERammsDepthFormat::Float32CM)
		{
			float Value;
			FMemory::Memcpy(&Value, Data + Index * 4, 4);
			return (FMath::IsFinite(Value) && Value > 0.0f) ? Value : -1.0f;
		}
		if (Format == ERammsDepthFormat::Uint16MM)
		{
			uint16 Value;
			FMemory::Memcpy(&Value, Data + Index * 2, 2);
			return Value > 0 ? Value * 0.1f : -1.0f; // 0 is "no return", not a surface at the lens
		}
		return -1.0f;
	}

	static ARammsDepthSheet* FirstSheet(UWorld* World)
	{
		for (TActorIterator<ARammsDepthSheet> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	static FAutoConsoleCommandWithWorldAndArgs DepthSheetCommand(
		TEXT("Ramms.DepthSheet"),
		TEXT("Depth sheet (live mesh from the depth camera): Ramms.DepthSheet [1|0|toggle]. No argument toggles."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (!World)
			{
				return;
			}
			const FString Arg = Args.Num() > 0 ? Args[0] : FString(TEXT("toggle"));
			bool		  bOn;
			if (Arg.Equals(TEXT("toggle"), ESearchCase::IgnoreCase))
			{
				bOn = ARammsDepthSheet::ToggleDepthSheets(World);
			}
			else
			{
				bOn = Arg == TEXT("1") || Arg.Equals(TEXT("on"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("true"), ESearchCase::IgnoreCase);
				ARammsDepthSheet::SetDepthSheetsEnabled(World, bOn);
			}
			UE_LOG(LogRammsDepthSheet, Display, TEXT("Depth sheet %s"), bOn ? TEXT("on") : TEXT("off"));
		}));

	static FAutoConsoleCommandWithWorldAndArgs DepthSheetBlockSizeCommand(
		TEXT("Ramms.DepthSheet.BlockSize"),
		TEXT("Depth sheet: the biggest block an object is drawn with, cm (BoxMaxSize). 0 draws each object as one box. "
			 "No argument prints it."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (!World)
			{
				return;
			}
			for (TActorIterator<ARammsDepthSheet> It(World); It; ++It)
			{
				if (Args.Num() > 0)
				{
					It->BoxMaxSize = FMath::Max(FCString::Atof(*Args[0]), 0.0f);
				}
				UE_LOG(LogRammsDepthSheet, Display, TEXT("%s: block size %.1f cm"), *It->GetName(), It->BoxMaxSize);
			}
		}));
} // namespace RammsDepthSheet

ARammsDepthSheet::ARammsDepthSheet()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	MeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("Sheet"));
	RootComponent = MeshComponent;
	// Placed at the camera's pose on every build: the actor's own transform does not move it.
	MeshComponent->SetUsingAbsoluteLocation(true);
	MeshComponent->SetUsingAbsoluteRotation(true);
	MeshComponent->SetUsingAbsoluteScale(true);
	// Taps go through to the world: URammsWorldTapLayer traces the visibility channel.
	MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MeshComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	// The camera projection's decal must not paint the camera image over the sheet's own material.
	MeshComponent->SetReceivesDecals(false);
	MeshComponent->SetGenerateOverlapEvents(false);
	MeshComponent->SetCastShadow(false);
	MeshComponent->SetVisibility(false);

	// In /RammsUI/Materials, which the game always cooks.
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultLook(TEXT("/RammsUI/Materials/M_DepthSheetCamera.M_DepthSheetCamera"));
	DefaultMaterial = DefaultLook.Object;
}

void ARammsDepthSheet::BeginPlay()
{
	Super::BeginPlay();
	// The operator's choices from the settings menu (the camera image), before the first build.
	if (const URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->ApplyTo(this);
	}
	ApplyLook();
	SetDepthSheetEnabled(bStartEnabled);
}

void ARammsDepthSheet::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ReleaseDepthBytes();
	HideCameraProjections(false);
	// The build holds copies only, never this actor: nothing to wait for, the result is dropped.
	bBuildInFlight = false;
	PendingBuild.Reset();
	Super::EndPlay(EndPlayReason);
}

void ARammsDepthSheet::ApplyLook()
{
	// The camera image on: the camera image material (M_DepthSheetCamera). Off: your own Material, or the
	// camera image material with the image turned down when there is none. A Material of your own that
	// reads CameraTexture / CameraImageAmount is still given them.
	UMaterialInterface* Look = (bShowCameraImage || !Material) ? DefaultMaterial.Get() : Material.Get();
	if (!Look)
	{
		Look = Material.Get();
	}
	if (!Look && GEngine)
	{
		Look = GEngine->VertexColorMaterial;
	}
	// A dynamic instance, so the camera image can be set on it; a material without the parameters ignores them.
	MaterialInstance = Look ? UMaterialInstanceDynamic::Create(Look, this) : nullptr;
	MeshComponent->SetMaterial(0, MaterialInstance ? static_cast<UMaterialInterface*>(MaterialInstance) : Look);
	if (MaterialInstance)
	{
		MaterialInstance->SetScalarParameterValue(TEXT("CameraImageAmount"), bShowCameraImage ? 1.0f : 0.0f);
		if (UTexture* Texture = BoundCameraTexture.Get())
		{
			MaterialInstance->SetTextureParameterValue(TEXT("CameraTexture"), Texture);
		}
	}
	// Never the component's own vertex colour override: it draws with a class-wide material that only
	// the editor's modelling tools set (UBaseDynamicMeshComponent::SetDefaultVertexColorMaterial). In a
	// game, the Jetson's package or -game, it is null and the renderer crashes on the sheet's first
	// frame.
	MeshComponent->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::None);
	MeshComponent->SetTwoSided(bTwoSided);
	MeshComponent->SetShadowsEnabled(false);
}

void ARammsDepthSheet::SetShowCameraImage(bool bShow)
{
	const bool bChanged = bShowCameraImage != bShow;
	bShowCameraImage = bShow;
	if (bChanged || !MaterialInstance)
	{
		ApplyLook(); // the switch picks the material, not only the image's amount
	}
}

void ARammsDepthSheet::UpdateCameraTexture(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth)
{
	if (!MaterialInstance)
	{
		return;
	}
	FString ColourID = ColorStreamID;
	if (ColourID.IsEmpty() && !Depth.GroupID.IsEmpty())
	{
		for (const FRammsCameraStreamInfo& Candidate : Provider.GetAvailableStreams())
		{
			if (Candidate.GroupID == Depth.GroupID && Candidate.StreamID != Depth.StreamID && Candidate.StreamRole == ERammsStreamRole::Color)
			{
				ColourID = Candidate.StreamID;
				break;
			}
		}
	}
	// The provider can swap the texture (a new size), so this is looked at on every build, and set on a change.
	UTexture* Texture = ColourID.IsEmpty() ? nullptr : Provider.GetStreamTexture(ColourID);
	if (Texture && Texture != BoundCameraTexture.Get())
	{
		BoundCameraTexture = Texture;
		MaterialInstance->SetTextureParameterValue(TEXT("CameraTexture"), Texture);
		UE_LOG(LogRammsDepthSheet, Log, TEXT("%s: camera image from '%s' (%s)"), *GetName(), *ColourID, *Texture->GetName());
	}
}

// -- On and off ------------------------------------------------------------------

void ARammsDepthSheet::SetDepthSheetEnabled(bool bEnable)
{
	if (bEnable == bEnabled && HasActorBegunPlay())
	{
		return;
	}
	bEnabled = bEnable;
	MeshComponent->SetVisibility(bEnable);
	if (bEnable)
	{
		ApplyLook();
		NextBuildTime = 0.0;
		bHasLastFrame = false; // rebuild at once, even from the frame shown before
		// Start afresh: what was remembered may be long out of date.
		Tracks.Reset();
		Background.Reset();
		BackgroundNear.Reset();
		LastBuildStart = 0.0;
		SetStatus(TEXT("waiting for depth"));
	}
	else
	{
		ReleaseDepthBytes();
		HideCameraProjections(false);
		SetStatus(TEXT("off"));
	}
	OnDepthSheetToggled.Broadcast(bEnable);
}

void ARammsDepthSheet::HideCameraProjections(bool bHide)
{
	if (!bHide)
	{
		for (const TWeakObjectPtr<URammsCameraProjectorComponent>& Projector : HiddenProjectors)
		{
			if (Projector.IsValid())
			{
				Projector->SetProjectionEnabled(true);
			}
		}
		HiddenProjectors.Reset();
		return;
	}
	// Projectors are made when a camera starts streaming, and the settings can show them again, so
	// this runs again from Tick.
	UWorld* World = GetWorld();
	for (TObjectIterator<URammsCameraProjectorComponent> It; It; ++It)
	{
		if (It->GetWorld() == World && It->IsProjectionEnabled())
		{
			It->SetProjectionEnabled(false);
			HiddenProjectors.AddUnique(*It);
		}
	}
}

bool ARammsDepthSheet::ToggleDepthSheet()
{
	SetDepthSheetEnabled(!bEnabled);
	return bEnabled;
}

int32 ARammsDepthSheet::SetDepthSheetsEnabled(const UObject* WorldContextObject, bool bEnable)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
	if (!World)
	{
		return 0;
	}
	int32 Count = 0;
	for (TActorIterator<ARammsDepthSheet> It(World); It; ++It)
	{
		It->SetDepthSheetEnabled(bEnable);
		++Count;
	}
	if (Count == 0 && bEnable)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ARammsDepthSheet* Sheet = World->SpawnActor<ARammsDepthSheet>(Params))
		{
			Sheet->SetDepthSheetEnabled(true);
			++Count;
		}
	}
	return Count;
}

bool ARammsDepthSheet::ToggleDepthSheets(const UObject* WorldContextObject)
{
	const bool bOn = !AreDepthSheetsEnabled(WorldContextObject);
	SetDepthSheetsEnabled(WorldContextObject, bOn);
	return bOn;
}

bool ARammsDepthSheet::AreDepthSheetsEnabled(const UObject* WorldContextObject)
{
	UWorld*					World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	const ARammsDepthSheet* First = World ? RammsDepthSheet::FirstSheet(World) : nullptr;
	return First && First->IsDepthSheetEnabled();
}

// -- Source --------------------------------------------------------------------

FString ARammsDepthSheet::GetResolvedDepthStreamID() const
{
	if (!DepthStreamID.IsEmpty())
	{
		return DepthStreamID;
	}
	if (const URammsCameraStreamSettings* Settings = GetDefault<URammsCameraStreamSettings>())
	{
		for (const FRammsCameraDataStream& Stream : Settings->SceneDataStreams)
		{
			if (Stream.Kind == ERammsCameraDataKind::Depth && !Stream.StreamID.IsEmpty())
			{
				return Stream.StreamID;
			}
		}
	}
	return TEXT("camera/scene/depth");
}

IRammsCameraProvider* ARammsDepthSheet::FindProvider(const FString& StreamID, UObject*& OutObject) const
{
	FRammsCameraStreamInfo Info;
	if (IRammsCameraProvider* Cached = Cast<IRammsCameraProvider>(CachedProvider.Get()))
	{
		if (Cached->GetStreamInfo(StreamID, Info))
		{
			OutObject = CachedProvider.Get();
			return Cached;
		}
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	// Actors implementing the interface, then components: the two kinds URammsCameraProjectionManager finds.
	TArray<AActor*> Actors;
	UGameplayStatics::GetAllActorsWithInterface(World, URammsCameraProvider::StaticClass(), Actors);
	for (AActor* Actor : Actors)
	{
		IRammsCameraProvider* Provider = Cast<IRammsCameraProvider>(Actor);
		if (Provider && Provider->GetStreamInfo(StreamID, Info))
		{
			const_cast<ARammsDepthSheet*>(this)->CachedProvider = Actor;
			OutObject = Actor;
			return Provider;
		}
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		for (UActorComponent* Component : It->GetComponents())
		{
			IRammsCameraProvider* Provider = IsValid(Component) ? Cast<IRammsCameraProvider>(Component) : nullptr;
			if (Provider && Provider->GetStreamInfo(StreamID, Info))
			{
				const_cast<ARammsDepthSheet*>(this)->CachedProvider = Component;
				OutObject = Component;
				return Provider;
			}
		}
	}
	return nullptr;
}

bool ARammsDepthSheet::FindGeometry(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth, FVector4& OutIntrinsics,
	FVector2D& OutSize, FTransform& OutPose)
{
	const auto Take = [&](const FRammsCameraStreamInfo& Info) {
		if (!Info.bHasExtrinsic || Info.Intrinsics.Num() < 4 || Info.Width <= 0 || Info.Height <= 0)
		{
			return false;
		}
		OutIntrinsics = FVector4(Info.Intrinsics[0], Info.Intrinsics[1], Info.Intrinsics[2], Info.Intrinsics[3]);
		OutSize = FVector2D(Info.Width, Info.Height);
		OutPose = Info.Extrinsic;
		return true;
	};
	// The UI bridge puts the intrinsics and pose on the depth frames; another producer may put them on
	// the colour. Intrinsics carry across sizes (they are used through normalized coordinates), so a
	// colour stream of another resolution still serves, as long as the depth is registered to it.
	if (Take(Depth))
	{
		return true;
	}
	if (!Depth.GroupID.IsEmpty())
	{
		for (const FRammsCameraStreamInfo& Candidate : Provider.GetAvailableStreams())
		{
			if (Candidate.GroupID == Depth.GroupID && Candidate.StreamID != Depth.StreamID && Take(Candidate))
			{
				return true;
			}
		}
	}
	return false;
}

void ARammsDepthSheet::RequestDepthBytes(UObject* ProviderObject)
{
	// Depth bytes reach a provider only while someone asks the stream bridge for them.
	AActor* ProviderOwner = Cast<AActor>(ProviderObject);
	if (!ProviderOwner)
	{
		if (const UActorComponent* Component = Cast<UActorComponent>(ProviderObject))
		{
			ProviderOwner = Component->GetOwner();
		}
	}
	URammsStreamCameraBridge* Bridge = ProviderOwner ? ProviderOwner->FindComponentByClass<URammsStreamCameraBridge>() : nullptr;
	if (Bridge == DepthBytesBridge.Get())
	{
		return;
	}
	ReleaseDepthBytes();
	if (Bridge)
	{
		Bridge->RequestDepthRawDataForwarding();
		DepthBytesBridge = Bridge;
	}
}

void ARammsDepthSheet::ReleaseDepthBytes()
{
	if (URammsStreamCameraBridge* Bridge = DepthBytesBridge.Get())
	{
		Bridge->ReleaseDepthRawDataForwarding();
	}
	DepthBytesBridge.Reset();
}

void ARammsDepthSheet::SetStatus(const FString& NewStatus)
{
	if (Status != NewStatus)
	{
		Status = NewStatus;
		UE_LOG(LogRammsDepthSheet, Log, TEXT("%s: %s"), *GetName(), *Status);
	}
}

// -- Building ------------------------------------------------------------------

void ARammsDepthSheet::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (bBuildInFlight && PendingBuild.IsReady())
	{
		bBuildInFlight = false;
		TSharedPtr<FBuildResult> Result = PendingBuild.Get();
		PendingBuild.Reset();
		if (Result.IsValid() && bEnabled)
		{
			ApplyBuild(*Result);
		}
	}

	if (bEnabled && bHideCameraProjection)
	{
		const double Now = FPlatformTime::Seconds();
		if (Now >= NextProjectionCheckTime)
		{
			NextProjectionCheckTime = Now + 0.5;
			HideCameraProjections(true);
		}
	}
	else if (HiddenProjectors.Num() > 0)
	{
		HideCameraProjections(false);
	}

	if (!bEnabled || bBuildInFlight)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < NextBuildTime)
	{
		return;
	}
	NextBuildTime = Now + 1.0 / FMath::Clamp(UpdateRateHz, 0.5f, 30.0f);
	TryStartBuild();
}

void ARammsDepthSheet::TryStartBuild()
{
	const FString		  StreamID = GetResolvedDepthStreamID();
	UObject*			  ProviderObject = nullptr;
	IRammsCameraProvider* Provider = FindProvider(StreamID, ProviderObject);
	if (!Provider)
	{
		SetStatus(FString::Printf(TEXT("no camera provider has the stream '%s' (is anything streaming depth?)"), *StreamID));
		return;
	}
	RequestDepthBytes(ProviderObject);

	FRammsCameraStreamInfo Depth;
	Provider->GetStreamInfo(StreamID, Depth);
	UpdateCameraTexture(*Provider, Depth);

	FBuildInput Input;
	FTransform	Pose;
	if (!FindGeometry(*Provider, Depth, Input.Intrinsics, Input.IntrinsicsSize, Pose))
	{
		SetStatus(FString::Printf(TEXT("'%s' has no intrinsics and pose (send them in the frames' metadata)"), *StreamID));
		return;
	}

	const TArray<uint8>* Raw = nullptr;
	EPixelFormat		 RawFormat = PF_Unknown;
	if (!Provider->GetStreamRawData(StreamID, Raw, RawFormat) || !Raw)
	{
		SetStatus(FString::Printf(TEXT("waiting for depth bytes on '%s'"), *StreamID));
		return;
	}

	Input.Format = Depth.DepthFormat != ERammsDepthFormat::Unknown ? Depth.DepthFormat : Provider->GetStreamDepthFormat(StreamID);
	if (Input.Format == ERammsDepthFormat::Unknown)
	{
		Input.Format = RawFormat == PF_R32_FLOAT ? ERammsDepthFormat::Float32CM : (RawFormat == PF_G16 ? ERammsDepthFormat::Uint16MM : ERammsDepthFormat::Unknown);
	}
	Input.Width = Depth.Width;
	Input.Height = Depth.Height;
	const int32 Expected = Input.Width * Input.Height * RammsDepthSheet::BytesPerPixel(Input.Format);
	if (Expected <= 0 || Raw->Num() != Expected)
	{
		SetStatus(FString::Printf(TEXT("'%s' sent %d bytes but is registered %dx%d (%d bytes)"), *StreamID, Raw->Num(), Input.Width,
			Input.Height, Expected));
		return;
	}

	// Skip a frame already built: the provider keeps the last frame's bytes between frames.
	uint32 Crc = FCrc::MemCrc32(Raw->GetData(), Raw->Num());
	Crc = FCrc::MemCrc32(&Pose, sizeof(FTransform), Crc);
	if (bHasLastFrame && Crc == LastFrameCrc)
	{
		return;
	}
	LastFrameCrc = Crc;
	bHasLastFrame = true;

	Input.Depth = *Raw;
	Input.Stride = FMath::Clamp(SampleStride, 1, 32);
	Input.MinDepth = MinDepth;
	Input.MaxDepth = FMath::Max(MaxDepth, MinDepth + 1.0f);
	Input.JumpRatio = MaxDepthJumpRatio;
	Input.JumpAbsolute = MaxDepthJumpAbsolute;
	Input.bFillBehindObjects = bFillBehindObjects;
	Input.FillMaxObjectWidth = FillMaxObjectWidth;
	Input.bDrawObjectsAsBoxes = bDrawObjectsAsBoxes;
	Input.MinBoxSamples = MinBoxSamples;
	Input.BoxDepthGuess = BoxDepthGuess;
	Input.MinBoxThickness = MinBoxThickness;
	Input.BoxSnapDown = BoxSnapDown;
	Input.BoxMaxSize = FMath::Max(BoxMaxSize, 0.0f);
	Input.CameraRotation = Pose.GetRotation();

	// Time since the last frame built, for the smoothing and the background's forgetting.
	const double Now = FPlatformTime::Seconds();
	Input.DeltaSeconds = LastBuildStart > 0.0 ? static_cast<float>(FMath::Min(Now - LastBuildStart, 2.0)) : 0.0f;
	LastBuildStart = Now;

	// The remembered background holds only while the camera stays put, and for the grid it was made on.
	const FIntPoint Grid((Input.Width - 1) / Input.Stride + 1, (Input.Height - 1) / Input.Stride + 1);
	const bool		bMoved = FVector::Dist(Pose.GetLocation(), BackgroundPose.GetLocation()) > 2.0
		|| FMath::RadiansToDegrees(Pose.GetRotation().AngularDistance(BackgroundPose.GetRotation())) > 1.0;
	if (!bRememberBackground || bMoved || Grid != BackgroundGrid)
	{
		Background.Reset();
		BackgroundNear.Reset();
	}
	Input.bRememberBackground = bRememberBackground;
	Input.BackgroundForgetSeconds = BackgroundForgetSeconds;
	Input.Background = Background;
	Input.BackgroundNear = BackgroundNear;

	// The tracks, world to this camera's frame.
	Input.bTrackBoxes = bTrackBoxes && bDrawObjectsAsBoxes;
	Input.BoxHoldSeconds = BoxHoldSeconds;
	Input.BoxGoneSeconds = BoxGoneSeconds;
	Input.BoxSizeSmoothing = BoxSizeSmoothing;
	Input.BoxMoveSmoothing = BoxMoveSmoothing;
	if (Input.bTrackBoxes)
	{
		FTransform Camera = Pose;
		Camera.SetScale3D(FVector::OneVector);
		if (TracksBoxMaxSize != Input.BoxMaxSize)
		{
			Tracks.Reset(); // the block size changed: boxes of the old size would hold on for BoxHoldSeconds
			TracksBoxMaxSize = Input.BoxMaxSize;
		}
		Input.Tracks = Tracks;
		for (FTrackedBox& Track : Input.Tracks)
		{
			Track.Centre = Camera.InverseTransformPosition(Track.Centre);
			for (FVector& Axis : Track.Axes)
			{
				Axis = Camera.InverseTransformVectorNoScale(Axis);
			}
		}
	}

	bBuildInFlight = true;
	PendingBuild = Async(EAsyncExecution::ThreadPool, [Input = MoveTemp(Input), Pose, Grid]() -> TSharedPtr<FBuildResult> {
		TSharedPtr<FBuildResult> Result = MakeShared<FBuildResult>();
		Result->BoxMaxSize = Input.BoxMaxSize;
		const double			 Start = FPlatformTime::Seconds();
		BuildSheet(Input, Result->Mesh, &Result->Boxes, &Result->State);
		Result->Pose = Pose;
		Result->Grid = Grid;
		Result->BuildMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		return Result;
	});
}

void ARammsDepthSheet::ApplyBuild(FBuildResult& Result)
{
	FTransform Pose = Result.Pose;
	Pose.SetScale3D(FVector::OneVector);
	MeshComponent->SetWorldTransform(Pose);
	TriangleCount = Result.Mesh.TriangleCount();
	LastBuildMs = static_cast<float>(Result.BuildMs);
	++BuildCount;
	MeshComponent->SetMesh(MoveTemp(Result.Mesh));

	Background = MoveTemp(Result.State.Background);
	BackgroundNear = MoveTemp(Result.State.BackgroundNear);
	BackgroundPose = Pose;
	BackgroundGrid = Result.Grid;
	Tracks = MoveTemp(Result.State.Tracks);
	if (Result.BoxMaxSize != TracksBoxMaxSize)
	{
		Tracks.Reset(); // built before the block size changed
	}
	for (FTrackedBox& Track : Tracks)
	{
		Track.Centre = Pose.TransformPosition(Track.Centre);
		for (FVector& Axis : Track.Axes)
		{
			Axis = Pose.TransformVectorNoScale(Axis);
		}
	}

	ObjectBoxes = MoveTemp(Result.Boxes);
	for (FRammsDepthObjectBox& Box : ObjectBoxes)
	{
		Box.Center = Pose.TransformPosition(Box.Center);
		Box.Rotation = (Pose.GetRotation() * Box.Rotation.Quaternion()).Rotator();
	}
	if (ObjectBoxes.Num() != BoxCount)
	{
		// On a change only: a log line per rebuild would be five a second.
		UE_LOG(LogRammsDepthSheet, Log, TEXT("%s: %d box(es)"), *GetName(), ObjectBoxes.Num());
		for (const FRammsDepthObjectBox& Box : ObjectBoxes)
		{
			UE_LOG(LogRammsDepthSheet, Log, TEXT("  centre %s, size %s cm, yaw %.0f, %d samples, %.0f cm guessed"), *Box.Center.ToCompactString(),
				*(Box.Extent * 2.0).ToCompactString(), Box.Rotation.Yaw, Box.SampleCount, Box.GuessedDepth);
		}
	}
	BoxCount = ObjectBoxes.Num();
	SetStatus(TriangleCount > 0 ? FString() : TEXT("the depth frame had nothing in range"));
}

namespace RammsDepthSheet
{
	/**
	 * An upright box: its centre, its axes (two horizontal, then up; unit, in the mesh's frame) and half
	 * sizes along them. Four vertices a face, so each face keeps its own normal and its own shade.
	 */
	static void AppendBox(FDynamicMesh3& Mesh, const FVector& Centre, const FVector (&Axes)[3], const FVector& Half,
		TFunctionRef<FVector2f(const FVector&)> CameraUV, int32 Group, bool bAllGuessed = false)
	{
		UE::Geometry::FDynamicMeshUVOverlay*	 UVs = Mesh.Attributes()->PrimaryUV();
		UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			for (const double Sign : { -1.0, 1.0 })
			{
				const FVector N = Axes[Axis] * Sign;
				FVector		  U = Axes[(Axis + 1) % 3] * Half[(Axis + 1) % 3];
				FVector		  V = Axes[(Axis + 2) % 3] * Half[(Axis + 2) % 3];
				if (FVector::DotProduct(FVector::CrossProduct(U, V), N) < 0.0)
				{
					Swap(U, V);
				}
				const FVector	   Face = Centre + N * Half[Axis];
				// Seen if it faces the camera (at the origin); a face turned away is a guess, alpha 0.
				// A box kept while hidden (box tracking) is a guess all over: the image there shows what hides it.
				const float		   Seen = !bAllGuessed && FVector::DotProduct(N, -Face) > 0.0 ? 1.0f : 0.0f;
				const FVector	   Corners[4] = { Face - U - V, Face + U - V, Face + U + V, Face - U + V };
				int32			   Vid[4];
				for (int32 i = 0; i < 4; ++i)
				{
					Vid[i] = Mesh.AppendVertex(Corners[i]);
					UVs->AppendElement(CameraUV(Corners[i]));
					Colors->AppendElement(FVector4f(1.0f, 1.0f, 1.0f, Seen));
				}
				// Outward: Unreal's triangle normal is (C-A) x (B-A), and U x V is N.
				for (const FIndex3i& Tri : { FIndex3i(Vid[0], Vid[2], Vid[1]), FIndex3i(Vid[0], Vid[3], Vid[2]) })
				{
					const int32 T = Mesh.AppendTriangle(Tri, Group);
					if (T >= 0)
					{
						UVs->SetTriangle(T, Tri);
						Colors->SetTriangle(T, Tri);
					}
				}
			}
		}
	}

	/** Where a camera-local point falls in the camera image (0..1): UnprojectToCameraLocal run forwards. */
	static FVector2f CameraUVOf(const ARammsDepthSheet::FBuildInput& Input, const FVector& P)
	{
		const double Ahead = FMath::Max(P.X, 1.0);
		return FVector2f(static_cast<float>((Input.Intrinsics.X * P.Y / Ahead + Input.Intrinsics.Z) / Input.IntrinsicsSize.X),
			static_cast<float>((Input.Intrinsics.W - Input.Intrinsics.Y * P.Z / Ahead) / Input.IntrinsicsSize.Y));
	}

	/**
	 * The near objects (Kind 1) as boxes. Each object is the samples joined to their neighbours without a
	 * depth jump; each gets the upright box with the smallest footprint over its points, extended back by
	 * a guess, since the camera sees only its front, but never past the background behind it.
	 */
	static void AddObjectBoxes(const ARammsDepthSheet::FBuildInput& Input, const TArray<float>& Grid, const TArray<float>& Back,
		const TArray<uint8>& Kind, int32 Cols, int32 Rows, TArray<bool>& Boxed, TArray<ARammsDepthSheet::FTrackedBox>& OutBoxes)
	{
		const int32 Stride = FMath::Max(1, Input.Stride);
		const auto	PointAt = [&](int32 Cell, float D) {
			 const FVector2D Normalized(((Cell % Cols) * Stride + 0.5) / Input.Width, ((Cell / Cols) * Stride + 0.5) / Input.Height);
			 return URammsDetectionWorldMarkers::UnprojectToCameraLocal(Normalized, D, Input.Intrinsics, Input.IntrinsicsSize);
		};
		// Neighbours on one object: within twice a sheet triangle's jump, since an object's side runs away
		// from the camera more steeply than its front.
		const auto Joined = [&Input](float A, float B) {
			return FMath::Abs(A - B) <= 2.0f * (FMath::Min(A, B) * Input.JumpRatio + Input.JumpAbsolute);
		};

		// World up as the camera sees it, and the view levelled: the boxes stand upright in the world.
		FVector Up = Input.CameraRotation.UnrotateVector(FVector::UpVector).GetSafeNormal();
		if (Up.IsNearlyZero())
		{
			Up = FVector::UpVector;
		}
		FVector Forward = (FVector::ForwardVector - Up * Up.X).GetSafeNormal();
		if (Forward.IsNearlyZero())
		{
			Forward = (FVector::RightVector - Up * Up.Y).GetSafeNormal(); // looking straight up or down
		}
		const FVector Side = FVector::CrossProduct(Up, Forward);

		TArray<bool> Visited;
		Visited.Init(false, Cols * Rows);
		TArray<int32>	  Stack, Members;
		TArray<FVector2D> Flat;
		TArray<double>	  Heights, Behind;
		TArray<float>	  Depths;
		TMap<FIntVector, TArray<int32>> Blocks;
		// The object's footprint turn: the smallest rectangle over its points flattened onto the floor plane,
		// or squared to the line of sight for a round front. Sets bRound.
		const auto FootprintAngle = [&](const TArray<int32>& Members, bool& bRoundOut) -> double {
			// The object's points, flattened onto the floor plane (Forward, Side) and their heights.
			Flat.Reset();
			Heights.Reset();
			Depths.Reset();
			for (const int32 Cell : Members)
			{
				const FVector P = PointAt(Cell, Grid[Cell]);
				Flat.Add(FVector2D(P | Forward, P | Side));
				Heights.Add(P | Up);
				Depths.Add(Grid[Cell]);
			}

			// The smallest footprint: a rectangle turned in 2 degree steps over a quarter turn. A flat front
			// (all a camera sees of most boxes) is a line, whose smallest rectangle lies along it.
			double	  BestArea = TNumericLimits<double>::Max(), BestAngle = 0.0;
			FVector2D Lo(0.0), Hi(0.0);
			for (int32 Step = 0; Step < 45; ++Step)
			{
				const double	Angle = FMath::DegreesToRadians(Step * 2.0);
				const FVector2D Ax(FMath::Cos(Angle), FMath::Sin(Angle)), Bx(-FMath::Sin(Angle), FMath::Cos(Angle));
				FVector2D		Min(TNumericLimits<double>::Max()), Max(TNumericLimits<double>::Lowest());
				for (const FVector2D& P : Flat)
				{
					const FVector2D Q(FVector2D::DotProduct(P, Ax), FVector2D::DotProduct(P, Bx));
					Min = FVector2D::Min(Min, Q);
					Max = FVector2D::Max(Max, Q);
				}
				const double Area = (Max.X - Min.X + 1.0) * (Max.Y - Min.Y + 1.0); // +1 cm: a line has no area to compare
				if (Area < BestArea)
				{
					BestArea = Area;
					BestAngle = Angle;
					Lo = Min;
					Hi = Max;
				}
			}
			// A round front (a ball, a bin) is not flat faces: below the top, the camera's view of flat faces
			// lies on the footprint's edges, but a curve bows in from them. Fitted as faces, a ball came out
			// half as deep as it is and turned. Round, the box is squared to the line of sight instead, and its
			// hidden depth guessed from its width, as for a box seen face-on.
			bool bRound = false; // as bRoundOut
			{
				double MaxH = TNumericLimits<double>::Lowest(), MinH = TNumericLimits<double>::Max();
				for (const double H : Heights)
				{
					MaxH = FMath::Max(MaxH, H);
					MinH = FMath::Min(MinH, H);
				}
				const double	TopCut = MaxH - FMath::Max(5.0, 0.1 * (MaxH - MinH));
				const FVector2D A0(FMath::Cos(BestAngle), FMath::Sin(BestAngle)), B0(-FMath::Sin(BestAngle), FMath::Cos(BestAngle));
				const double	Tol = FMath::Max(3.0, 0.1 * FMath::Min(Hi.X - Lo.X, Hi.Y - Lo.Y) + 0.05 * FMath::Max(Hi.X - Lo.X, Hi.Y - Lo.Y));
				int32			Counted = 0, Inside = 0;
				for (int32 i = 0; i < Flat.Num(); ++i)
				{
					if (Heights[i] >= TopCut)
					{
						continue;
					}
					const FVector2D Q(FVector2D::DotProduct(Flat[i], A0), FVector2D::DotProduct(Flat[i], B0));
					const double	Edge = FMath::Min(FMath::Min(Q.X - Lo.X, Hi.X - Q.X), FMath::Min(Q.Y - Lo.Y, Hi.Y - Q.Y));
					++Counted;
					Inside += Edge > Tol ? 1 : 0;
				}
				bRound = Counted >= Input.MinBoxSamples && Inside >= 0.25 * Counted;
				if (bRound)
				{
					FVector2D Centroid(0.0);
					for (const FVector2D& P : Flat)
					{
						Centroid += P;
					}
					Centroid /= double(Flat.Num());
					BestAngle = FMath::Atan2(Centroid.Y, Centroid.X);
					const FVector2D A1(FMath::Cos(BestAngle), FMath::Sin(BestAngle)), B1(-FMath::Sin(BestAngle), FMath::Cos(BestAngle));
					Lo = FVector2D(TNumericLimits<double>::Max());
					Hi = FVector2D(TNumericLimits<double>::Lowest());
					for (const FVector2D& P : Flat)
					{
						const FVector2D Q(FVector2D::DotProduct(P, A1), FVector2D::DotProduct(P, B1));
						Lo = FVector2D::Min(Lo, Q);
						Hi = FVector2D::Max(Hi, Q);
					}
				}
			}
			bRoundOut = bRound;
			return BestAngle;
		};

		// One box over these samples, its footprint turned by Angle about up.
		const auto FitBox = [&](const TArray<int32>& Members, double BestAngle, bool bRound) {
			Flat.Reset();
			Heights.Reset();
			Depths.Reset();
			for (const int32 Cell : Members)
			{
				const FVector P = PointAt(Cell, Grid[Cell]);
				Flat.Add(FVector2D(P | Forward, P | Side));
				Heights.Add(P | Up);
				Depths.Add(Grid[Cell]);
			}
			FVector2D Lo(TNumericLimits<double>::Max()), Hi(TNumericLimits<double>::Lowest());
			{
				const FVector2D A(FMath::Cos(BestAngle), FMath::Sin(BestAngle)), B(-FMath::Sin(BestAngle), FMath::Cos(BestAngle));
				for (const FVector2D& P : Flat)
				{
					const FVector2D Q(FVector2D::DotProduct(P, A), FVector2D::DotProduct(P, B));
					Lo = FVector2D::Min(Lo, Q);
					Hi = FVector2D::Max(Hi, Q);
				}
			}
			const FVector2D Ax(FMath::Cos(BestAngle), FMath::Sin(BestAngle)), Bx(-FMath::Sin(BestAngle), FMath::Cos(BestAngle));

			// Back: along the axis nearer the line of sight, away from the camera (which is the origin).
			const FVector2D Mid = (Lo + Hi) * 0.5;
			const FVector2D View = (Ax * Mid.X + Bx * Mid.Y).GetSafeNormal();
			const int32		K = FMath::Abs(FVector2D::DotProduct(View, Ax)) >= FMath::Abs(FVector2D::DotProduct(View, Bx)) ? 0 : 1;
			const double	Dir = FVector2D::DotProduct(View, K == 0 ? Ax : Bx) >= 0.0 ? 1.0 : -1.0;
			const double	Near = Dir > 0.0 ? Lo[K] : -Hi[K]; // signed so that further from the camera is larger
			const double	Far = Dir > 0.0 ? Hi[K] : -Lo[K];
			const double	Width = Hi[1 - K] - Lo[1 - K];
			// Guess the hidden depth only when the camera saw no side of it. Seen from a corner, two faces show
			// and the footprint is already measured: stretching it to its width made a 50 x 40 box 50 x 50.
			// A side is judged below the top, since the top face, when it shows, runs back from the front too.
			double MaxHeight = TNumericLimits<double>::Lowest(), MinHeight = TNumericLimits<double>::Max();
			for (const double H : Heights)
			{
				MaxHeight = FMath::Max(MaxHeight, H);
				MinHeight = FMath::Min(MinHeight, H);
			}
			const double TopBand = MaxHeight - FMath::Max(5.0, 0.1 * (MaxHeight - MinHeight));
			double		 SideNear = TNumericLimits<double>::Max(), SideFar = TNumericLimits<double>::Lowest();
			for (int32 i = 0; i < Flat.Num(); ++i)
			{
				if (Heights[i] < TopBand)
				{
					const double Along = Dir * FVector2D::DotProduct(Flat[i], K == 0 ? Ax : Bx);
					SideNear = FMath::Min(SideNear, Along);
					SideFar = FMath::Max(SideFar, Along);
				}
			}
			const bool bSideSeen = !bRound && SideFar > SideNear && SideFar - SideNear >= 0.25 * Width;
			double	   NewFar = Near + FMath::Max3(Far - Near, bSideSeen ? 0.0 : Width * Input.BoxDepthGuess, double(Input.MinBoxThickness));
			if (Input.bFillBehindObjects)
			{
				// The background filled in behind it, where along this axis: the median, so one stray sample
				// does not cut the box short.
				Behind.Reset();
				for (const int32 Cell : Members)
				{
					if (Back[Cell] > Grid[Cell])
					{
						const FVector	P = PointAt(Cell, Back[Cell]);
						const FVector2D F(P | Forward, P | Side);
						Behind.Add(Dir * FVector2D::DotProduct(F, K == 0 ? Ax : Bx));
					}
				}
				if (Behind.Num() > 0)
				{
					Behind.Sort();
					NewFar = FMath::Min(NewFar, Behind[Behind.Num() / 2] - 1.0);
				}
			}
			NewFar = FMath::Max(NewFar, Far);
			if (Dir > 0.0)
			{
				Hi[K] = NewFar;
			}
			else
			{
				Lo[K] = -NewFar;
			}
			const double Thin = Input.MinBoxThickness;
			for (int32 i = 0; i < 2; ++i)
			{
				const double Grow = FMath::Max(0.0, Thin - (Hi[i] - Lo[i])) * 0.5;
				Lo[i] -= Grow;
				Hi[i] += Grow;
			}
			double Bottom = TNumericLimits<double>::Max(), Top = TNumericLimits<double>::Lowest();
			for (const double H : Heights)
			{
				Bottom = FMath::Min(Bottom, H);
				Top = FMath::Max(Top, H);
			}
			// Stand it on what is under it. Where an object meets the floor its depth is the floor's, so those
			// samples are not found as part of it and the box stops short above the floor: look a few rows
			// below its lowest sample in each column, and if the surface there is close below, reach down to it.
			// (On a sloping surface this takes the lower side; BoxSnapDown keeps that small.)
			if (Input.BoxSnapDown > 0.0f)
			{
				Behind.Reset();
				TMap<int32, int32> LowestRow; // column -> lowest row of this object in it
				for (const int32 Cell : Members)
				{
					int32& Lowest = LowestRow.FindOrAdd(Cell % Cols, -1);
					Lowest = FMath::Max(Lowest, Cell / Cols);
				}
				for (const TPair<int32, int32>& Column : LowestRow)
				{
					// The lowest point a few rows down: the first may still be the object's own foot.
					double Lowest = TNumericLimits<double>::Max();
					for (int32 Row = Column.Value + 1; Row < FMath::Min(Rows, Column.Value + 9); ++Row)
					{
						const int32 Cell = Row * Cols + Column.Key;
						if (Kind[Cell] != 1 && Back[Cell] > 0.0f)
						{
							Lowest = FMath::Min(Lowest, PointAt(Cell, Back[Cell]) | Up);
						}
					}
					if (Lowest < TNumericLimits<double>::Max())
					{
						Behind.Add(Lowest);
					}
				}
				if (Behind.Num() > 0)
				{
					Behind.Sort();
					const double Below = Behind[Behind.Num() / 2];
					if (Below < Bottom && Bottom - Below <= Input.BoxSnapDown)
					{
						Bottom = Below;
					}
				}
			}
			const double Grow = FMath::Max(0.0, Thin - (Top - Bottom)) * 0.5;
			Bottom -= Grow;
			Top += Grow;

			const FVector Axes[3] = { Forward * Ax.X + Side * Ax.Y, Forward * Bx.X + Side * Bx.Y, Up };
			const FVector Centre = Axes[0] * ((Lo.X + Hi.X) * 0.5) + Axes[1] * ((Lo.Y + Hi.Y) * 0.5) + Up * ((Bottom + Top) * 0.5);
			const FVector Half((Hi.X - Lo.X) * 0.5, (Hi.Y - Lo.Y) * 0.5, (Top - Bottom) * 0.5);

			Depths.Sort();
			for (const int32 Cell : Members)
			{
				Boxed[Cell] = true;
			}
			ARammsDepthSheet::FTrackedBox& Box = OutBoxes.AddDefaulted_GetRef();
			Box.Centre = Centre;
			Box.Axes[0] = Axes[0];
			Box.Axes[1] = Axes[1];
			Box.Axes[2] = Axes[2];
			Box.Half = Half;
			Box.SampleCount = Members.Num();
			Box.Depth = Depths[Depths.Num() / 2];
			Box.GuessedDepth = static_cast<float>(NewFar - Far);
			Box.Hits = 1;
		};

		for (int32 Seed = 0; Seed < Cols * Rows; ++Seed)
		{
			if (Kind[Seed] != 1 || Visited[Seed])
			{
				continue;
			}
			Members.Reset();
			Stack.Reset();
			Stack.Add(Seed);
			Visited[Seed] = true;
			while (Stack.Num() > 0)
			{
				const int32 Cell = Stack.Pop(EAllowShrinking::No);
				Members.Add(Cell);
				const int32 Row = Cell / Cols, Col = Cell % Cols;
				const int32 Next[4] = { Col > 0 ? Cell - 1 : -1, Col + 1 < Cols ? Cell + 1 : -1, Row > 0 ? Cell - Cols : -1,
					Row + 1 < Rows ? Cell + Cols : -1 };
				for (const int32 N : Next)
				{
					if (N >= 0 && Kind[N] == 1 && !Visited[N] && Joined(Grid[Cell], Grid[N]))
					{
						Visited[N] = true;
						Stack.Add(N);
					}
				}
			}
			if (Members.Num() < Input.MinBoxSamples)
			{
				continue; // drawn as triangles
			}
			bool		 bRound = false;
			const double Angle = FootprintAngle(Members, bRound);
			const float	 Block = Input.BoxMaxSize;
			if (Block <= 0.0f)
			{
				FitBox(Members, Angle, bRound);
				continue;
			}
			// Blocks no bigger than BoxMaxSize: the object's samples cut by a grid fixed to the levelled view
			// (so a block stays where it is while the camera holds still), each fitted on its own but turned
			// as the whole object is, so its blocks line up. A block with too few samples is left as triangles.
			Blocks.Reset();
			for (const int32 Cell : Members)
			{
				const FVector P = PointAt(Cell, Grid[Cell]);
				const FIntVector Key(FMath::FloorToInt32((P | Forward) / Block), FMath::FloorToInt32((P | Side) / Block),
					FMath::FloorToInt32((P | Up) / Block));
				Blocks.FindOrAdd(Key).Add(Cell);
			}
			const int32 MinBlockSamples = FMath::Max(3, Input.MinBoxSamples / 2);
			for (const TPair<FIntVector, TArray<int32>>& Piece : Blocks)
			{
				if (Piece.Value.Num() >= MinBlockSamples)
				{
					FitBox(Piece.Value, Angle, bRound);
				}
			}
		}
	}

	/** What the camera sees where a box is now: what decides whether a box not found this build is kept. */
	enum class EBoxView : uint8
	{
		OutOfView, // not in the image: kept, the camera has looked away
		Hidden,	   // mostly something nearer: kept, it is behind that
		Gone,	   // mostly something further: the camera sees through where it was
		There	   // at its own depth: kept, though not found as an object this build
	};

	static void BoxCorners(const ARammsDepthSheet::FTrackedBox& Box, FVector (&Out)[8])
	{
		for (int32 i = 0; i < 8; ++i)
		{
			Out[i] = Box.Centre + Box.Axes[0] * (i & 1 ? Box.Half.X : -Box.Half.X) + Box.Axes[1] * (i & 2 ? Box.Half.Y : -Box.Half.Y)
				+ Box.Axes[2] * (i & 4 ? Box.Half.Z : -Box.Half.Z);
		}
	}

	static EBoxView ViewOfBox(const ARammsDepthSheet::FBuildInput& Input, const ARammsDepthSheet::FTrackedBox& Box, const TArray<float>& Grid,
		int32 Cols, int32 Rows)
	{
		const int32 Stride = FMath::Max(1, Input.Stride);
		FVector		Corners[8];
		BoxCorners(Box, Corners);
		double NearX = TNumericLimits<double>::Max(), FarX = TNumericLimits<double>::Lowest();
		double MinC = TNumericLimits<double>::Max(), MaxC = TNumericLimits<double>::Lowest(), MinR = MinC, MaxR = MaxC;
		for (const FVector& C : Corners)
		{
			if (C.X <= 1.0)
			{
				return EBoxView::OutOfView; // reaching behind the camera: too close to judge
			}
			NearX = FMath::Min(NearX, C.X);
			FarX = FMath::Max(FarX, C.X);
			const FVector2f UV = CameraUVOf(Input, C);
			const double	Col = UV.X * Input.Width / Stride, Row = UV.Y * Input.Height / Stride;
			MinC = FMath::Min(MinC, Col);
			MaxC = FMath::Max(MaxC, Col);
			MinR = FMath::Min(MinR, Row);
			MaxR = FMath::Max(MaxR, Row);
		}
		const int32 C0 = FMath::Max(0, FMath::FloorToInt(MinC)), C1 = FMath::Min(Cols - 1, FMath::CeilToInt(MaxC));
		const int32 R0 = FMath::Max(0, FMath::FloorToInt(MinR)), R1 = FMath::Min(Rows - 1, FMath::CeilToInt(MaxR));
		if (C0 > C1 || R0 > R1)
		{
			return EBoxView::OutOfView;
		}
		// Depths are along the ray, the box's along the view axis: near enough at these angles, and the
		// tolerance is a depth jump either way.
		int32 Valid = 0, Nearer = 0, Further = 0;
		for (int32 Row = R0; Row <= R1; ++Row)
		{
			for (int32 Col = C0; Col <= C1; ++Col)
			{
				const float D = Grid[Row * Cols + Col];
				if (D <= 0.0f)
				{
					continue;
				}
				const double Tol = 2.0 * (D * Input.JumpRatio + Input.JumpAbsolute);
				++Valid;
				Nearer += D < NearX - Tol ? 1 : 0;
				Further += D > FarX + Tol ? 1 : 0;
			}
		}
		if (Valid == 0)
		{
			return EBoxView::OutOfView;
		}
		// The rectangle round a box takes in some background beside it, so "gone" needs most of it further.
		if (Nearer >= 0.25 * Valid)
		{
			return EBoxView::Hidden;
		}
		return Further >= 0.6 * Valid ? EBoxView::Gone : EBoxView::There;
	}

	/** How far a smoothing with time constant Tau moves in DeltaSeconds: 1 is all the way. */
	static double SmoothAlpha(float DeltaSeconds, float Tau)
	{
		return Tau <= 0.0f ? 1.0 : 1.0 - FMath::Exp(-FMath::Max(DeltaSeconds, 0.0f) / Tau);
	}

	/**
	 * Box tracking: match this build's boxes (Found) to the last build's tracks (Input.Tracks), both in this
	 * camera's frame. Pieces that fall inside one track are joined into it. A track matched is smoothed
	 * towards what was found, unless something nearer hides part of it (what was found is then only the
	 * part in view: it keeps its size). A track not matched is kept while it is hidden, out of view, or
	 * still there at its depth, and dropped once the camera sees through it. Returns the tracks to keep.
	 */
	static TArray<ARammsDepthSheet::FTrackedBox> TrackBoxes(const ARammsDepthSheet::FBuildInput& Input,
		const TArray<ARammsDepthSheet::FTrackedBox>& Found, const TArray<float>& Grid, int32 Cols, int32 Rows)
	{
		using FTrackedBox = ARammsDepthSheet::FTrackedBox;
		const TArray<FTrackedBox>& Old = Input.Tracks;

		// Each found box to the track it belongs to: one that holds its centre, else the nearest within reach.
		TArray<int32> Owner;
		Owner.Init(INDEX_NONE, Found.Num());
		for (int32 f = 0; f < Found.Num(); ++f)
		{
			double BestDistance = TNumericLimits<double>::Max();
			for (int32 t = 0; t < Old.Num(); ++t)
			{
				const FTrackedBox& Track = Old[t];
				const FVector	   Offset = Found[f].Centre - Track.Centre;
				const double	   Distance = Offset.Size();
				bool			   bInside = true;
				for (int32 i = 0; i < 3; ++i)
				{
					bInside &= FMath::Abs(Offset | Track.Axes[i]) <= Track.Half[i] * 1.15 + 10.0;
				}
				const double Reach = FMath::Max(30.0, 1.5 * Track.Half.GetMax());
				if ((bInside || Distance <= Reach) && Distance < BestDistance)
				{
					BestDistance = Distance;
					Owner[f] = t;
				}
			}
		}

		TArray<FTrackedBox> Out;
		for (int32 t = 0; t < Old.Num(); ++t)
		{
			FTrackedBox Track = Old[t];
			TArray<int32, TInlineAllocator<4>> Pieces;
			for (int32 f = 0; f < Found.Num(); ++f)
			{
				if (Owner[f] == t)
				{
					Pieces.Add(f);
				}
			}
			const EBoxView View = ViewOfBox(Input, Track, Grid, Cols, Rows);
			if (Pieces.Num() == 0)
			{
				Track.Unseen += Input.DeltaSeconds;
				const bool bDrop = Track.Unseen > Input.BoxHoldSeconds || (View == EBoxView::Gone && Track.Unseen > Input.BoxGoneSeconds);
				if (!bDrop)
				{
					Track.bHidden = View != EBoxView::There;
					Out.Add(Track);
				}
				continue;
			}

			// What was found of it: one box as it is, or several joined, in the track's axes.
			FTrackedBox Seen = Found[Pieces[0]];
			if (Pieces.Num() > 1)
			{
				FVector Lo(TNumericLimits<double>::Max()), Hi(TNumericLimits<double>::Lowest());
				Seen.SampleCount = 0;
				for (const int32 f : Pieces)
				{
					FVector Corners[8];
					BoxCorners(Found[f], Corners);
					for (const FVector& C : Corners)
					{
						const FVector Q(C | Track.Axes[0], C | Track.Axes[1], C | Track.Axes[2]);
						Lo = Lo.ComponentMin(Q);
						Hi = Hi.ComponentMax(Q);
					}
					Seen.SampleCount += Found[f].SampleCount;
					Seen.GuessedDepth = FMath::Max(Seen.GuessedDepth, Found[f].GuessedDepth);
				}
				const FVector Mid = (Lo + Hi) * 0.5;
				Seen.Centre = Track.Axes[0] * Mid.X + Track.Axes[1] * Mid.Y + Track.Axes[2] * Mid.Z;
				Seen.Half = (Hi - Lo) * 0.5;
				Seen.Axes[0] = Track.Axes[0];
				Seen.Axes[1] = Track.Axes[1];
				Seen.Axes[2] = Track.Axes[2];
			}

			// Its turn from the track's, about up, taken to the nearest quarter turn: a box turned 90 degrees
			// is the same box with its sides swapped.
			const FVector& Up = Track.Axes[2];
			double		   Turn = FMath::Atan2(FVector::CrossProduct(Track.Axes[0], Seen.Axes[0]) | Up, Track.Axes[0] | Seen.Axes[0]);
			const int32	   Quarters = FMath::RoundToInt(Turn / UE_HALF_PI);
			Turn -= Quarters * UE_HALF_PI;
			if (Quarters % 2 != 0)
			{
				Swap(Seen.Half.X, Seen.Half.Y);
			}

			Track.Unseen = 0.0f;
			Track.bHidden = false;
			++Track.Hits;
			Track.SampleCount = Seen.SampleCount;
			Track.Depth = Seen.Depth;
			if (View == EBoxView::Hidden)
			{
				// Partly behind something: what was found is the part in view, smaller than the object.
				// Keep the track's size and place; only let it grow.
				Track.Half = Track.Half.ComponentMax(Seen.Half);
			}
			else
			{
				const double Move = SmoothAlpha(Input.DeltaSeconds, Input.BoxMoveSmoothing);
				const double Size = SmoothAlpha(Input.DeltaSeconds, Input.BoxSizeSmoothing);
				Track.Centre = FMath::Lerp(Track.Centre, Seen.Centre, Move);
				Track.Half = FMath::Lerp(Track.Half, Seen.Half, Size);
				Track.GuessedDepth = FMath::Lerp(Track.GuessedDepth, Seen.GuessedDepth, float(Size));
				const FQuat Spin(Up, Turn * Move);
				Track.Axes[0] = Spin.RotateVector(Track.Axes[0]).GetSafeNormal();
				Track.Axes[1] = FVector::CrossProduct(Up, Track.Axes[0]).GetSafeNormal();
			}
			Out.Add(Track);
		}
		for (int32 f = 0; f < Found.Num(); ++f)
		{
			if (Owner[f] == INDEX_NONE)
			{
				Out.Add(Found[f]); // new: Hits 1
			}
		}
		return Out;
	}
} // namespace RammsDepthSheet

void ARammsDepthSheet::BuildSheet(const FBuildInput& Input, FDynamicMesh3& Mesh, TArray<FRammsDepthObjectBox>* OutLocalBoxes, FBuildState* OutState)
{
	if (OutLocalBoxes)
	{
		OutLocalBoxes->Reset();
	}
	if (OutState)
	{
		// Nothing built keeps what was carried in: an empty frame forgets nothing.
		OutState->Tracks = Input.Tracks;
		OutState->Background = Input.Background;
		OutState->BackgroundNear = Input.BackgroundNear;
	}
	Mesh = FDynamicMesh3();
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	UE::Geometry::FDynamicMeshUVOverlay*	 UVs = Mesh.Attributes()->PrimaryUV();
	UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();

	const int32 Bpp = RammsDepthSheet::BytesPerPixel(Input.Format);
	if (Bpp == 0 || Input.Width <= 0 || Input.Height <= 0 || Input.Depth.Num() != Input.Width * Input.Height * Bpp
		|| FMath::IsNearlyZero(Input.Intrinsics.X) || FMath::IsNearlyZero(Input.Intrinsics.Y))
	{
		return;
	}

	const int32 Stride = FMath::Max(1, Input.Stride);
	const int32 Cols = (Input.Width - 1) / Stride + 1;
	const int32 Rows = (Input.Height - 1) / Stride + 1;
	const uint8* Data = Input.Depth.GetData();

	// Pass 1: the grid's depths.
	TArray<float> Grid;
	Grid.SetNumUninitialized(Cols * Rows);
	float Furthest = 0.0f; // above 0 once any sample is in range
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		const int32 Y = Row * Stride;
		for (int32 Col = 0; Col < Cols; ++Col)
		{
			float D = RammsDepthSheet::SampleCM(Data, Y * Input.Width + Col * Stride, Input.Format);
			if (D < Input.MinDepth || D > Input.MaxDepth)
			{
				D = -1.0f;
			}
			else
			{
				Furthest = FMath::Max(Furthest, D);
			}
			Grid[Row * Cols + Col] = D;
		}
	}
	if (Furthest <= 0.0f)
	{
		return;
	}

	// Which surface each sample belongs to (also the triangles' polygroups):
	//   Seen   -- the background as the camera saw it,
	//   Behind -- a near object's sample, whose background was filled in (FillBehindObjects),
	// a near object's own triangles are group Object, and the boxes drawn for near objects BoxGroup.
	enum : uint8
	{
		Seen = 0,
		Behind = 1,
		Object = 2,
		BoxGroup = 3
	};
	TArray<uint8> Kind;
	Kind.Init(Seen, Cols * Rows);
	TArray<float> Back = Grid;
	const bool	  bFindObjects = Input.bFillBehindObjects || Input.bDrawObjectsAsBoxes;
	if (bFindObjects)
	{
		FillBehindObjects(Input, Grid, Cols, Rows, Back, Kind);
		if (!Input.bFillBehindObjects)
		{
			Back = Grid; // found, for the boxes, but nothing filled in behind them
		}
	}

	// The remembered background (bRememberBackground): the furthest surface seen lately at each sample.
	// Where something stands in front of it now, that is a near object, whatever its width, and the
	// remembered surface goes behind it -- what the camera saw there, not a guess.
	if (Input.bRememberBackground)
	{
		const int32	  Count = Cols * Rows;
		const bool	  bCarried = Input.Background.Num() == Count && Input.BackgroundNear.Num() == Count;
		TArray<float> Memory = bCarried ? Input.Background : TArray<float>();
		TArray<float> Nearer = bCarried ? Input.BackgroundNear : TArray<float>();
		if (!bCarried)
		{
			Memory.Init(-1.0f, Count);
			Nearer.Init(0.0f, Count);
		}
		for (int32 Cell = 0; Cell < Count; ++Cell)
		{
			// This frame's background here: what was seen, or what was filled in behind a near object. The
			// filled-in part is remembered too, so a still object keeps its background when, in a later frame,
			// it is no longer found as an object (another object beside it makes the two too wide).
			const float D = Grid[Cell], M = Memory[Cell], B = Back[Cell];
			if (D <= 0.0f)
			{
				continue; // no return: keep what was remembered
			}
			const float Tol = D * Input.JumpRatio + Input.JumpAbsolute;
			if (M > 0.0f && M - D > Tol && M - B > B * Input.JumpRatio + Input.JumpAbsolute)
			{
				if (bFindObjects)
				{
					Kind[Cell] = Behind;
				}
				if (Input.bFillBehindObjects)
				{
					Back[Cell] = M;
				}
				// Something has stood here a while: it is the background now (a chair put down).
				Nearer[Cell] += Input.DeltaSeconds;
				if (Nearer[Cell] >= Input.BackgroundForgetSeconds)
				{
					Memory[Cell] = D;
					Nearer[Cell] = 0.0f;
				}
			}
			else
			{
				Memory[Cell] = FMath::Max(B, D); // the same surface, or further: seen again
				Nearer[Cell] = 0.0f;
			}
		}
		if (OutState)
		{
			OutState->Background = MoveTemp(Memory);
			OutState->BackgroundNear = MoveTemp(Nearer);
		}
	}

	const auto OneSurface = [&Input](float A, float B, float C) {
		const float Lo = FMath::Min3(A, B, C), Hi = FMath::Max3(A, B, C);
		return Hi - Lo <= Lo * Input.JumpRatio + Input.JumpAbsolute;
	};

	// One sheet over a grid of depths: a vertex per used sample (UV and colour element ids follow the
	// vertex ids, as every vertex gets one of each), and two triangles per grid cell, each only where its
	// three corners are on one surface.
	const auto AddLayer = [&](const TArray<float>& Depths, TFunctionRef<bool(int32)> Uses, TFunctionRef<int32(int32, int32, int32)> GroupOf) {
		TArray<int32> Vid;
		Vid.Init(INDEX_NONE, Cols * Rows);
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			for (int32 Col = 0; Col < Cols; ++Col)
			{
				const int32 Cell = Row * Cols + Col;
				const float D = Depths[Cell];
				if (D <= 0.0f || !Uses(Cell))
				{
					continue;
				}
				// The pixel's centre, normalized, then the markers' own unprojection: same convention as the
				// projector (X along the view, Y right, Z up), so the sheet sits on the projected image.
				const FVector2D Normalized((Col * Stride + 0.5) / Input.Width, (Row * Stride + 0.5) / Input.Height);
				const FVector	Local = URammsDetectionWorldMarkers::UnprojectToCameraLocal(Normalized, D, Input.Intrinsics, Input.IntrinsicsSize);
				Vid[Cell] = Mesh.AppendVertex(Local);
				UVs->AppendElement(FVector2f(Normalized));
				// White; alpha 1 where the camera saw this surface, 0 where it is a guess (filled in behind an
				// object), where the camera image shows something else and is best left off.
				const bool bGuessed = &Depths == &Back && Kind[Cell] == Behind;
				Colors->AppendElement(FVector4f(1.0f, 1.0f, 1.0f, bGuessed ? 0.0f : 1.0f));
			}
		}
		const auto AddTriangle = [&](int32 GA, int32 GB, int32 GC) {
			const int32 A = Vid[GA], B = Vid[GB], C = Vid[GC];
			if (A == INDEX_NONE || B == INDEX_NONE || C == INDEX_NONE || !OneSurface(Depths[GA], Depths[GB], Depths[GC]))
			{
				return;
			}
			const int32 T = Mesh.AppendTriangle(A, B, C, GroupOf(GA, GB, GC));
			if (T >= 0)
			{
				UVs->SetTriangle(T, FIndex3i(A, B, C));
				Colors->SetTriangle(T, FIndex3i(A, B, C));
			}
		};
		for (int32 Row = 0; Row + 1 < Rows; ++Row)
		{
			for (int32 Col = 0; Col + 1 < Cols; ++Col)
			{
				const int32 TL = Row * Cols + Col, TR = TL + 1, BL = TL + Cols, BR = BL + 1;
				// Wound to face the camera (Unreal's normal is (C-A) x (B-A)): right is +Y, down is -Z.
				// The diagonal is chosen per cell by the closer pair, so a slanted edge is cut along itself.
				if (FMath::Abs(Depths[TL] - Depths[BR]) <= FMath::Abs(Depths[TR] - Depths[BL]))
				{
					AddTriangle(TL, BL, BR);
					AddTriangle(TL, BR, TR);
				}
				else
				{
					AddTriangle(TL, BL, TR);
					AddTriangle(TR, BL, BR);
				}
			}
		}
	};

	Mesh.EnableTriangleGroups(Seen);
	// The far layer first: everything the camera saw, with the background carried on behind near objects.
	// Without the fill, the near objects are left out of it: they are drawn on their own below.
	const bool bFill = Input.bFillBehindObjects;
	AddLayer(
		Back, [bFill, &Kind](int32 Cell) { return bFill || Kind[Cell] != Behind; },
		[&Kind](int32 A, int32 B, int32 C) { return (Kind[A] | Kind[B] | Kind[C]) != Seen ? int32(Behind) : int32(Seen); });

	// Then the near objects, in front of it: as boxes where there is enough of one to fit, else as triangles.
	TArray<bool> Boxed;
	Boxed.Init(false, Cols * Rows);
	if (Input.bDrawObjectsAsBoxes)
	{
		TArray<FTrackedBox> Found;
		RammsDepthSheet::AddObjectBoxes(Input, Grid, Back, Kind, Cols, Rows, Boxed, Found);
		TArray<FTrackedBox> Tracks = Input.bTrackBoxes ? RammsDepthSheet::TrackBoxes(Input, Found, Grid, Cols, Rows) : Found;
		const auto CameraUV = [&Input](const FVector& P) { return RammsDepthSheet::CameraUVOf(Input, P); };
		for (const FTrackedBox& Box : Tracks)
		{
			// A box found once is drawn when it is big enough to trust; a small one waits for a second
			// sighting, so a stray fragment does not flash up for a frame.
			if (Input.bTrackBoxes && Box.Hits < 2 && Box.SampleCount < 3 * Input.MinBoxSamples)
			{
				continue;
			}
			RammsDepthSheet::AppendBox(Mesh, Box.Centre, Box.Axes, Box.Half, CameraUV, BoxGroup, Box.bHidden);
			if (OutLocalBoxes)
			{
				FRammsDepthObjectBox& Out = OutLocalBoxes->AddDefaulted_GetRef();
				Out.Center = Box.Centre;
				Out.Extent = Box.Half;
				Out.Rotation = FRotationMatrix::MakeFromXZ(Box.Axes[0], Box.Axes[2]).Rotator();
				Out.SampleCount = Box.SampleCount;
				Out.Depth = Box.Depth;
				Out.GuessedDepth = Box.GuessedDepth;
			}
		}
		if (OutState)
		{
			OutState->Tracks = Input.bTrackBoxes ? MoveTemp(Tracks) : TArray<FTrackedBox>();
		}
	}
	if (bFindObjects)
	{
		AddLayer(
			Grid, [&Kind, &Boxed](int32 Cell) { return Kind[Cell] == Behind && !Boxed[Cell]; },
			[](int32, int32, int32) { return int32(Object); });
	}

	UE::Geometry::FMeshNormals::InitializeOverlayToPerVertexNormals(Mesh.Attributes()->PrimaryNormals(), false);
}

void ARammsDepthSheet::FillBehindObjects(
	const FBuildInput& Input, const TArray<float>& Grid, int32 Cols, int32 Rows, TArray<float>& OutBack, TArray<uint8>& OutKind)
{
	// Row by row. A near object is a run of samples clearly nearer than what lies to either side of it
	// within FillMaxObjectWidth: a closing (the furthest depth in a window, then the nearest of those)
	// takes away every near bump narrower than the window and keeps the rest -- a floor, a wall, a far
	// doorway -- as it is. Behind each such run the background is drawn across from the samples either
	// side of it, interpolating INVERSE depth, which is linear across the image for any plane: a wall or
	// floor carries on behind the object exactly, not bowed. Along rows rather than columns because the
	// surface beside an object at the same height is the one behind it (a column would bridge the floor
	// below to the wall above).
	const int32	  Radius = FMath::Max(1, FMath::RoundToInt(Input.FillMaxObjectWidth * Cols * 0.5f));
	// The image's edges are padded with their own samples (Far is kept for Radius columns beyond each
	// edge). Clamping the windows instead made them lopsided at the edges, and lifted any surface running
	// towards the camera there -- a side wall, seen at the edge of the image -- into a "near object".
	TArray<float> Far, Closed;
	Far.SetNumUninitialized(Cols + 2 * Radius);
	Closed.SetNumUninitialized(Cols);

	for (int32 Row = 0; Row < Rows; ++Row)
	{
		const float* G = &Grid[Row * Cols];
		for (int32 Padded = 0; Padded < Cols + 2 * Radius; ++Padded)
		{
			const int32 Col = Padded - Radius;
			float		M = -1.0f;
			for (int32 K = Col - Radius; K <= Col + Radius; ++K)
			{
				M = FMath::Max(M, G[FMath::Clamp(K, 0, Cols - 1)]);
			}
			Far[Padded] = M;
		}
		for (int32 Col = 0; Col < Cols; ++Col)
		{
			float M = TNumericLimits<float>::Max();
			for (int32 Padded = Col; Padded <= Col + 2 * Radius; ++Padded) // Col - Radius .. Col + Radius
			{
				if (Far[Padded] > 0.0f)
				{
					M = FMath::Min(M, Far[Padded]);
				}
			}
			Closed[Col] = M < TNumericLimits<float>::Max() ? M : -1.0f;
		}

		// Near samples: in front of the closed background by more than a depth jump.
		uint8* Kind = &OutKind[Row * Cols];
		for (int32 Col = 0; Col < Cols; ++Col)
		{
			const float D = G[Col];
			if (D > 0.0f && Closed[Col] > 0.0f && Closed[Col] - D > D * Input.JumpRatio + Input.JumpAbsolute)
			{
				Kind[Col] = 1; // Behind
			}
		}

		// Fill each run of them from the background samples either side.
		float* Back = &OutBack[Row * Cols];
		for (int32 Col = 0; Col < Cols;)
		{
			if (Kind[Col] != 1)
			{
				++Col;
				continue;
			}
			const int32 Start = Col;
			while (Col < Cols && Kind[Col] == 1)
			{
				++Col;
			}
			const int32 End = Col - 1;
			int32		Left = Start - 1, Right = End + 1;
			while (Left >= 0 && G[Left] <= 0.0f)
			{
				--Left;
			}
			while (Right < Cols && G[Right] <= 0.0f)
			{
				++Right;
			}
			const bool bLeft = Left >= 0 && Kind[Left] != 1, bRight = Right < Cols && Kind[Right] != 1;
			for (int32 K = Start; K <= End; ++K)
			{
				float Value = Closed[K];
				if (bLeft && bRight)
				{
					const float T = float(K - Left) / float(Right - Left);
					Value = 1.0f / FMath::Lerp(1.0f / G[Left], 1.0f / G[Right], T);
				}
				// Never put the background in front of the object it is behind.
				Back[K] = FMath::Max(Value, G[K]);
			}
		}
	}
}
