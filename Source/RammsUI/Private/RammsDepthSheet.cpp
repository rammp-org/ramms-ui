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
#include "Engine/Texture2D.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "Misc/Crc.h"
#include "UObject/ConstructorHelpers.h"
#include "RammsCameraStreamSettings.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsStreamCameraBridge.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsDepthSheet, Log, All);

using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FIndex3i;

struct ARammsDepthSheet::FBuildResult
{
	FDynamicMesh3 Mesh;
	FTransform	  Pose;
	double		  BuildMs = 0.0;

	// The colour frame the sheet was textured with (ColorMode Camera), taken with the depth frame.
	bool		  bTextured = false;
	TArray<uint8> ColorBytes;
	int32		  ColorWidth = 0;
	int32		  ColorHeight = 0;
	EPixelFormat  ColorFormat = PF_Unknown;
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

	static FAutoConsoleCommandWithWorldAndArgs DepthSheetColorCommand(
		TEXT("Ramms.DepthSheet.Color"),
		TEXT("What colours the depth sheet: Ramms.DepthSheet.Color camera|normal|distance."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (!World || Args.Num() == 0)
			{
				UE_LOG(LogRammsDepthSheet, Display, TEXT("Ramms.DepthSheet.Color camera|normal|distance"));
				return;
			}
			const FString& Arg = Args[0];
			const ERammsDepthSheetColor Mode = Arg.StartsWith(TEXT("n"), ESearchCase::IgnoreCase) ? ERammsDepthSheetColor::Normal
				: Arg.StartsWith(TEXT("d"), ESearchCase::IgnoreCase)							  ? ERammsDepthSheetColor::Distance
																								  : ERammsDepthSheetColor::Camera;
			ARammsDepthSheet::SetDepthSheetsColorMode(World, Mode);
			UE_LOG(LogRammsDepthSheet, Display, TEXT("Depth sheet colour: %s"), *UEnum::GetDisplayValueAsText(Mode).ToString());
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
	MeshComponent->SetGenerateOverlapEvents(false);
	MeshComponent->SetCastShadow(false);
	MeshComponent->SetVisibility(false);

	// In /RammsUI/Materials, which the game always cooks.
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultLook(TEXT("/RammsUI/Materials/M_DepthSheet.M_DepthSheet"));
	DefaultMaterial = DefaultLook.Object;
}

void ARammsDepthSheet::BeginPlay()
{
	Super::BeginPlay();
	ApplyLook();
	SetDepthSheetEnabled(bStartEnabled);
}

void ARammsDepthSheet::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ReleaseDepthBytes();
	ReleaseColorBytes();
	// The build holds copies only, never this actor: nothing to wait for, the result is dropped.
	bBuildInFlight = false;
	PendingBuild.Reset();
	Super::EndPlay(EndPlayReason);
}

void ARammsDepthSheet::ApplyLook()
{
	if (!Material && DefaultMaterial && !LookInstance)
	{
		LookInstance = UMaterialInstanceDynamic::Create(DefaultMaterial, this);
	}
	UMaterialInterface* Look = Material ? Material.Get() : (LookInstance ? static_cast<UMaterialInterface*>(LookInstance) : DefaultMaterial.Get());
	if (!Look && GEngine)
	{
		Look = GEngine->VertexColorMaterial;
	}
	MeshComponent->SetMaterial(0, Look);
	// Never the component's own vertex colour override: it draws with a class-wide material that only
	// the editor's modelling tools set (UBaseDynamicMeshComponent::SetDefaultVertexColorMaterial). In a
	// game, the Jetson's package or -game, it is null and the renderer crashes on the sheet's first
	// frame. M_DepthSheet shows the vertex colours itself.
	MeshComponent->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::None);
	UpdateLookParams();
	MeshComponent->SetTwoSided(bTwoSided);
	MeshComponent->SetShadowsEnabled(false);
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
		SetStatus(TEXT("waiting for depth"));
	}
	else
	{
		ReleaseDepthBytes();
		ReleaseColorBytes();
		SetStatus(TEXT("off"));
	}
	OnDepthSheetToggled.Broadcast(bEnable);
}

void ARammsDepthSheet::SetColorMode(ERammsDepthSheetColor NewMode)
{
	if (ColorMode == NewMode)
	{
		return;
	}
	ColorMode = NewMode;
	if (ColorMode != ERammsDepthSheetColor::Camera)
	{
		ReleaseColorBytes();
	}
	bHasLastFrame = false; // rebuild at once, in the new colours
	UpdateLookParams();
}

void ARammsDepthSheet::SetDepthSheetsColorMode(const UObject* WorldContextObject, ERammsDepthSheetColor NewMode)
{
	if (UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull) : nullptr)
	{
		for (TActorIterator<ARammsDepthSheet> It(World); It; ++It)
		{
			It->SetColorMode(NewMode);
		}
	}
}

FString ARammsDepthSheet::GetResolvedColorStreamID() const
{
	return ResolvedColorStream;
}

void ARammsDepthSheet::UpdateLookParams()
{
	if (!LookInstance)
	{
		return;
	}
	const bool bShowImage = ColorMode == ERammsDepthSheetColor::Camera && bLastBuildTextured && CameraTexture;
	if (CameraTexture)
	{
		LookInstance->SetTextureParameterValue(TEXT("CameraImage"), CameraTexture);
	}
	LookInstance->SetScalarParameterValue(TEXT("TextureAmount"), bShowImage ? 1.0f : 0.0f);
	LookInstance->SetScalarParameterValue(TEXT("NormalAmount"), ColorMode == ERammsDepthSheetColor::Normal ? 1.0f : 0.0f);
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

void ARammsDepthSheet::RequestColorBytes(UObject* ProviderObject)
{
	// As RequestDepthBytes, for every stream's bytes (the colour frames among them).
	AActor* ProviderOwner = Cast<AActor>(ProviderObject);
	if (!ProviderOwner)
	{
		if (const UActorComponent* Component = Cast<UActorComponent>(ProviderObject))
		{
			ProviderOwner = Component->GetOwner();
		}
	}
	URammsStreamCameraBridge* Bridge = ProviderOwner ? ProviderOwner->FindComponentByClass<URammsStreamCameraBridge>() : nullptr;
	if (Bridge == ColorBytesBridge.Get())
	{
		return;
	}
	ReleaseColorBytes();
	if (Bridge)
	{
		Bridge->RequestRawDataForwarding();
		ColorBytesBridge = Bridge;
	}
}

void ARammsDepthSheet::ReleaseColorBytes()
{
	if (URammsStreamCameraBridge* Bridge = ColorBytesBridge.Get())
	{
		Bridge->ReleaseRawDataForwarding();
	}
	ColorBytesBridge.Reset();
}

FString ARammsDepthSheet::FindColorStream(IRammsCameraProvider& Provider, const FRammsCameraStreamInfo& Depth) const
{
	FRammsCameraStreamInfo Info;
	if (!ColorStreamID.IsEmpty())
	{
		return Provider.GetStreamInfo(ColorStreamID, Info) ? ColorStreamID : FString();
	}
	// The depth camera's colour sibling: the stream bridge groups a camera's streams.
	if (!Depth.GroupID.IsEmpty())
	{
		for (const FRammsCameraStreamInfo& Candidate : Provider.GetAvailableStreams())
		{
			if (Candidate.GroupID == Depth.GroupID && Candidate.StreamID != Depth.StreamID && !Candidate.bIsDepth
				&& Candidate.StreamRole == ERammsStreamRole::Color)
			{
				return Candidate.StreamID;
			}
		}
	}
	if (const URammsCameraStreamSettings* Settings = GetDefault<URammsCameraStreamSettings>())
	{
		if (!Settings->SceneColorStreamID.IsEmpty() && Provider.GetStreamInfo(Settings->SceneColorStreamID, Info))
		{
			return Settings->SceneColorStreamID;
		}
	}
	return FString();
}

void ARammsDepthSheet::UploadCameraImage(FBuildResult& Result)
{
	const int32 Width = Result.ColorWidth, Height = Result.ColorHeight;
	if (Width <= 0 || Height <= 0 || Result.ColorBytes.Num() != Width * Height * 4)
	{
		return;
	}
	if (!CameraTexture || CameraTexture->GetSizeX() != Width || CameraTexture->GetSizeY() != Height
		|| CameraTexture->GetPixelFormat() != Result.ColorFormat)
	{
		CameraTexture = UTexture2D::CreateTransient(Width, Height, Result.ColorFormat, TEXT("DepthSheetCameraImage"));
		if (!CameraTexture)
		{
			return;
		}
		CameraTexture->SRGB = true; // a camera image, as the camera widgets show it
		CameraTexture->Filter = TF_Bilinear;
		CameraTexture->AddressX = TA_Clamp;
		CameraTexture->AddressY = TA_Clamp;
		CameraTexture->UpdateResource();
	}
	// The render thread reads the bytes after this returns: its own copy, freed when it is done.
	uint8* Bytes = static_cast<uint8*>(FMemory::Malloc(Result.ColorBytes.Num()));
	FMemory::Memcpy(Bytes, Result.ColorBytes.GetData(), Result.ColorBytes.Num());
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height);
	CameraTexture->UpdateTextureRegions(0, 1, Region, Width * 4, 4, Bytes, [](uint8* Data, const FUpdateTextureRegion2D* Regions) {
		FMemory::Free(Data);
		delete Regions;
	});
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
	Input.NearColor = NearColor;
	Input.FarColor = FarColor;
	Input.bFillBehindObjects = bFillBehindObjects;
	Input.FillMaxObjectWidth = FillMaxObjectWidth;
	Input.FilledBrightness = FilledBrightness;

	// The colour frame to texture it with, taken now with the depth: it stays on this geometry, where
	// the live image would slide over it between rebuilds.
	TSharedPtr<FBuildResult> Colour = MakeShared<FBuildResult>();
	ResolvedColorStream.Reset();
	if (ColorMode == ERammsDepthSheetColor::Camera)
	{
		ResolvedColorStream = FindColorStream(*Provider, Depth);
		FRammsCameraStreamInfo ColorInfo;
		if (!ResolvedColorStream.IsEmpty() && Provider->GetStreamInfo(ResolvedColorStream, ColorInfo))
		{
			RequestColorBytes(ProviderObject);
			const TArray<uint8>* ColorRaw = nullptr;
			EPixelFormat		 ColorFormat = PF_Unknown;
			if (Provider->GetStreamRawData(ResolvedColorStream, ColorRaw, ColorFormat) && ColorRaw
				&& (ColorFormat == PF_B8G8R8A8 || ColorFormat == PF_R8G8B8A8) && ColorInfo.Width > 0 && ColorInfo.Height > 0
				&& ColorRaw->Num() == ColorInfo.Width * ColorInfo.Height * 4)
			{
				Colour->bTextured = true;
				Colour->ColorBytes = *ColorRaw;
				Colour->ColorWidth = ColorInfo.Width;
				Colour->ColorHeight = ColorInfo.Height;
				Colour->ColorFormat = ColorFormat;
				Input.bTextured = true;
				// The colour camera's own calibration and pose, when it has them: each vertex is projected
				// into it. Without them the colour is taken to be registered to the depth.
				if (ColorInfo.bHasExtrinsic && ColorInfo.Intrinsics.Num() >= 4)
				{
					FTransform DepthPose = Pose, ColorPose = ColorInfo.Extrinsic;
					DepthPose.SetScale3D(FVector::OneVector);
					ColorPose.SetScale3D(FVector::OneVector);
					Input.bProjectToColor = true;
					Input.ColorIntrinsics = FVector4(ColorInfo.Intrinsics[0], ColorInfo.Intrinsics[1], ColorInfo.Intrinsics[2], ColorInfo.Intrinsics[3]);
					Input.ColorSize = FVector2D(ColorInfo.Width, ColorInfo.Height);
					Input.DepthToColor = DepthPose.GetRelativeTransform(ColorPose);
				}
			}
		}
	}
	else
	{
		ReleaseColorBytes();
	}

	bBuildInFlight = true;
	PendingBuild = Async(EAsyncExecution::ThreadPool, [Input = MoveTemp(Input), Pose, Colour]() -> TSharedPtr<FBuildResult> {
		TSharedPtr<FBuildResult> Result = Colour;
		const double			 Start = FPlatformTime::Seconds();
		BuildSheet(Input, Result->Mesh);
		Result->Pose = Pose;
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
	if (Result.bTextured)
	{
		UploadCameraImage(Result);
	}
	bLastBuildTextured = Result.bTextured && CameraTexture != nullptr;
	UpdateLookParams();
	++BuildCount;
	MeshComponent->SetMesh(MoveTemp(Result.Mesh));
	SetStatus(TriangleCount > 0 ? FString() : TEXT("the depth frame had nothing in range"));
}

void ARammsDepthSheet::BuildSheet(const FBuildInput& Input, FDynamicMesh3& Mesh)
{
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

	// Pass 1: the grid's depths, so colours can span the range actually seen.
	TArray<float> Grid;
	Grid.SetNumUninitialized(Cols * Rows);
	float Nearest = TNumericLimits<float>::Max(), Furthest = 0.0f;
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
				Nearest = FMath::Min(Nearest, D);
				Furthest = FMath::Max(Furthest, D);
			}
			Grid[Row * Cols + Col] = D;
		}
	}
	if (Furthest <= 0.0f)
	{
		return;
	}
	const float Span = FMath::Max(Furthest - Nearest, 1.0f);

	// Which surface each sample belongs to (also the triangles' polygroups):
	//   Seen   -- the background as the camera saw it,
	//   Behind -- a near object's sample, whose background was filled in (FillBehindObjects),
	// and a near object's own triangles are group Object.
	enum : uint8
	{
		Seen = 0,
		Behind = 1,
		Object = 2
	};
	TArray<uint8> Kind;
	Kind.Init(Seen, Cols * Rows);
	TArray<float> Back = Grid;
	if (Input.bFillBehindObjects)
	{
		FillBehindObjects(Input, Grid, Cols, Rows, Back, Kind);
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
				const bool bFilled = &Depths == &Back && Kind[Cell] == Behind;
				// Where the colour image saw this point: its UV, and alpha 1 to show the image there (the
				// default material's TextureAmount). Off the image, behind the colour camera, or on the
				// filled-in background (where the image shows the object in front), alpha 0.
				FVector2f UV(Normalized);
				float	  ImageWeight = 0.0f;
				if (Input.bTextured)
				{
					bool bInView = true;
					if (Input.bProjectToColor)
					{
						const FVector P = Input.DepthToColor.TransformPosition(Local);
						bInView = P.X > 1.0 && Input.ColorSize.X > 0.0 && Input.ColorSize.Y > 0.0;
						if (bInView)
						{
							// UnprojectToCameraLocal inverted: Local = (depth, CamX, -CamY), CamX = (u - cx) * depth / fx.
							UV = FVector2f(
								static_cast<float>((Input.ColorIntrinsics.Z + Input.ColorIntrinsics.X * P.Y / P.X) / Input.ColorSize.X),
								static_cast<float>((Input.ColorIntrinsics.W - Input.ColorIntrinsics.Y * P.Z / P.X) / Input.ColorSize.Y));
						}
					}
					bInView = bInView && UV.X >= 0.0f && UV.X <= 1.0f && UV.Y >= 0.0f && UV.Y <= 1.0f;
					ImageWeight = (bInView && !bFilled) ? 1.0f : 0.0f;
				}
				UVs->AppendElement(UV);
				FLinearColor C = FLinearColor::LerpUsingHSV(Input.NearColor, Input.FarColor, FMath::Clamp((D - Nearest) / Span, 0.0f, 1.0f));
				if (bFilled)
				{
					// A guess, and shown as one: dimmer, and grey under the camera image, which saw the
					// object here, not what is behind it.
					C = Input.bTextured ? FLinearColor(0.3f, 0.31f, 0.33f) : C * Input.FilledBrightness;
				}
				else if (Input.bTextured && ImageWeight < 0.5f)
				{
					C = FLinearColor(0.3f, 0.31f, 0.33f); // the depth camera saw it, the colour camera didn't
				}
				Colors->AppendElement(FVector4f(C.R, C.G, C.B, ImageWeight));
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
	AddLayer(
		Back, [](int32) { return true; },
		[&Kind](int32 A, int32 B, int32 C) { return (Kind[A] | Kind[B] | Kind[C]) != Seen ? int32(Behind) : int32(Seen); });
	// Then the near objects themselves, in front of it.
	if (Input.bFillBehindObjects)
	{
		AddLayer(
			Grid, [&Kind](int32 Cell) { return Kind[Cell] == Behind; }, [](int32, int32, int32) { return int32(Object); });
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
	TArray<float> Far, Closed;
	Far.SetNumUninitialized(Cols);
	Closed.SetNumUninitialized(Cols);

	for (int32 Row = 0; Row < Rows; ++Row)
	{
		const float* G = &Grid[Row * Cols];
		for (int32 Col = 0; Col < Cols; ++Col)
		{
			float M = -1.0f;
			for (int32 K = FMath::Max(0, Col - Radius); K <= FMath::Min(Cols - 1, Col + Radius); ++K)
			{
				M = FMath::Max(M, G[K]);
			}
			Far[Col] = M;
		}
		for (int32 Col = 0; Col < Cols; ++Col)
		{
			float M = TNumericLimits<float>::Max();
			for (int32 K = FMath::Max(0, Col - Radius); K <= FMath::Min(Cols - 1, Col + Radius); ++K)
			{
				if (Far[K] > 0.0f)
				{
					M = FMath::Min(M, Far[K]);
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
