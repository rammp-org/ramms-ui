// Copyright Epic Games, Inc. All Rights Reserved.

#include "RammsCameraProjectorComponent.h"
#include "Components/DecalComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RHI.h"
#include "UObject/ConstructorHelpers.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsPGM, Log, All);

static bool IsVulkanRHI()
{
	return GDynamicRHI && FCString::Stristr(GDynamicRHI->GetName(), TEXT("Vulkan")) != nullptr;
}

int32 URammsCameraProjectorComponent::GetEffectiveStencilValue() const
{
	if (bAutoDisableStencilOnVulkan && IsVulkanRHI())
	{
		return 0; // disable stencil mask — UE-227727
	}
	return TargetStencilValue;
}

URammsCameraProjectorComponent::URammsCameraProjectorComponent()
{
	PrimaryComponentTick.bCanEverTick = false;

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultPointCloud(TEXT("/RammsUI/Materials/M_PointCloud.M_PointCloud"));
	if (DefaultPointCloud.Succeeded())
	{
		PointCloudMaterial = DefaultPointCloud.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultSplats(TEXT("/RammsUI/Materials/M_PointCloudSplat.M_PointCloudSplat"));
	if (DefaultSplats.Succeeded())
	{
		SplatMaterial = DefaultSplats.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultTextureCopy(TEXT("/RammsUI/Materials/M_TextureCopy.M_TextureCopy"));
	if (DefaultTextureCopy.Succeeded())
	{
		TextureCopyMaterial = DefaultTextureCopy.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultDepthFill(TEXT("/RammsUI/Materials/M_DepthFill.M_DepthFill"));
	if (DefaultDepthFill.Succeeded())
	{
		DepthFillMaterial = DefaultDepthFill.Object;
	}
	// ProcMeshComponent is created lazily in EnsurePGMCreated() because
	// this component is often instantiated via NewObject (not SpawnActor),
	// which means CreateDefaultSubobject would silently fail at runtime.
}

void URammsCameraProjectorComponent::BeginPlay()
{
	Super::BeginPlay();
	EnsureDecalCreated();
}

#if WITH_EDITOR
void URammsCameraProjectorComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	UpdateDecalSize();
	UpdateMaterialParameters();

	if (PropertyChangedEvent.Property && (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(URammsCameraProjectorComponent, bEnablePGM) || PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(URammsCameraProjectorComponent, PGMMaterial)))
	{
		MaybeUpdatePGM();
	}

	if (ProcMeshComponent && PropertyChangedEvent.Property)
	{
		FName PropName = PropertyChangedEvent.Property->GetFName();
		if (PropName == GET_MEMBER_NAME_CHECKED(URammsCameraProjectorComponent, bPGMRenderCustomDepth) || PropName == GET_MEMBER_NAME_CHECKED(URammsCameraProjectorComponent, PGMCustomStencilValue))
		{
			ProcMeshComponent->SetRenderCustomDepth(bPGMRenderCustomDepth);
			ProcMeshComponent->SetCustomDepthStencilValue(FMath::Clamp(PGMCustomStencilValue, 0, 255));
		}
	}
}
#endif

// ── Internal ───────────────────────────────────────────────────────

void URammsCameraProjectorComponent::EnsureDecalCreated()
{
	if (DecalComponent || !ProjectionMaterial || !GetOwner())
		return;

	DecalComponent = NewObject<UDecalComponent>(GetOwner());
	DecalComponent->SetupAttachment(this);
	DecalComponent->RegisterComponent();
	DecalComponent->SetFadeScreenSize(0.0f); // never fade by screen size

	MaterialInstance = UMaterialInstanceDynamic::Create(ProjectionMaterial, this);
	DecalComponent->SetDecalMaterial(MaterialInstance);

	UpdateDecalSize();
	UpdateMaterialParameters();

	const FString RHIName = GDynamicRHI ? GDynamicRHI->GetName() : TEXT("Unknown");
	const int32	  EffectiveStencil = GetEffectiveStencilValue();

	UE_LOG(LogRammsPGM, Log,
		TEXT("Decal created: Size=%s Loc=%s Inflate=%.1f RHI=%s StencilCfg=%d Effective=%d AutoDisableVulkan=%d"),
		*DecalComponent->DecalSize.ToString(),
		*DecalComponent->GetRelativeLocation().ToString(),
		DecalBoundsInflation,
		*RHIName,
		TargetStencilValue,
		EffectiveStencil,
		bAutoDisableStencilOnVulkan ? 1 : 0);

	if (EffectiveStencil != TargetStencilValue)
	{
		UE_LOG(LogRammsPGM, Warning,
			TEXT("Stencil mask auto-disabled on %s (UE-227727: SceneTexture:CustomStencil broken in decal materials on Vulkan). "
				 "Projection frustum masking still active. Set bAutoDisableStencilOnVulkan=false to force stencil test."),
			*RHIName);
	}
}

void URammsCameraProjectorComponent::UpdateDecalSize()
{
	if (!DecalComponent)
		return;

	const float Fx = FMath::Max(FocalLengthX, 1.0f);
	const float Fy = FMath::Max(FocalLengthY, 1.0f);

	// Conservative half-extents of the frustum at max distance. A fisheye sees up to and past
	// 90 degrees off its axis, where its focal length says nothing about the extent: a cube.
	const bool	bFisheye = CameraModel == ERammsCameraModel::Equidistant;
	const float HalfWidth = bFisheye ? MaxProjectionDistance : MaxProjectionDistance * (float)ImageWidth / (2.0f * Fx);
	const float HalfHeight = bFisheye ? MaxProjectionDistance : MaxProjectionDistance * (float)ImageHeight / (2.0f * Fy);
	const float HalfDepth = bFisheye ? MaxProjectionDistance : MaxProjectionDistance * 0.5f;

	// Inflate decal volume for culling robustness. The projection material
	// handles the actual frustum masking, so oversized bounds are safe.
	const float Inflate = FMath::Max(DecalBoundsInflation, 1.0f);

	// DecalSize = half-extents (X=depth, Y=width, Z=height)
	const float InflatedHalfDepth = HalfDepth * Inflate;
	DecalComponent->DecalSize = FVector(InflatedHalfDepth, HalfWidth * Inflate, HalfHeight * Inflate);

	// DecalSize is a raw member — manually dirty the render state so the
	// render proxy and culling bounds are recalculated.
	DecalComponent->MarkRenderStateDirty();
}

void URammsCameraProjectorComponent::UpdateMaterialParameters()
{
	if (!MaterialInstance)
		return;

	MaterialInstance->SetVectorParameterValue(
		FName("Intrinsics"),
		FLinearColor(FocalLengthX, FocalLengthY, PrincipalPointX, PrincipalPointY));

	MaterialInstance->SetVectorParameterValue(
		FName("ImageSize"),
		FLinearColor((float)ImageWidth, (float)ImageHeight, 0.0f, 0.0f));

	MaterialInstance->SetScalarParameterValue(FName("FadeWidth"), FadeWidth);
	MaterialInstance->SetScalarParameterValue(FName("TargetStencil"), (float)GetEffectiveStencilValue());

	// The lens model, packed as RammsProjection.ush's "Lens models" reads it.
	const auto	 D = [this](int32 Index) { return Distortion.IsValidIndex(Index) ? Distortion[Index] : 0.0f; };
	FLinearColor Distortion0(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor Distortion1(0.0f, 0.0f, 0.0f, 0.0f);
	switch (CameraModel)
	{
		case ERammsCameraModel::BrownConrady:
			Distortion0 = FLinearColor(D(0), D(1), D(2), D(3)); // k1 k2 p1 p2
			Distortion1 = FLinearColor(D(4), D(5), D(6), D(7)); // k3 k4 k5 k6
			break;
		case ERammsCameraModel::Equidistant:
			Distortion0 = FLinearColor(D(0), D(1), D(2), D(3)); // k1 k2 k3 k4
			break;
		default:
			break;
	}
	MaterialInstance->SetScalarParameterValue(FName("CameraModel"), static_cast<float>(static_cast<uint8>(CameraModel)));
	MaterialInstance->SetVectorParameterValue(FName("Distortion"), Distortion0);
	MaterialInstance->SetVectorParameterValue(FName("Distortion2"), Distortion1);
	MaterialInstance->SetScalarParameterValue(FName("LensLimit"), GetLensLimit());

	UpdateCameraTransformParameters();
}

void URammsCameraProjectorComponent::UpdateCameraTransformParameters()
{
	if (!MaterialInstance)
		return;

	const FTransform& WorldXform = GetComponentTransform();
	const FVector	  Pos = WorldXform.GetLocation();
	const FVector	  Fwd = WorldXform.GetUnitAxis(EAxis::X);
	const FVector	  Right = WorldXform.GetUnitAxis(EAxis::Y);
	const FVector	  Up = WorldXform.GetUnitAxis(EAxis::Z);

	MaterialInstance->SetVectorParameterValue(FName("CameraWorldPos"),
		FLinearColor(Pos.X, Pos.Y, Pos.Z, 0.0f));
	MaterialInstance->SetVectorParameterValue(FName("CameraForward"),
		FLinearColor(Fwd.X, Fwd.Y, Fwd.Z, 0.0f));
	MaterialInstance->SetVectorParameterValue(FName("CameraRight"),
		FLinearColor(Right.X, Right.Y, Right.Z, 0.0f));
	MaterialInstance->SetVectorParameterValue(FName("CameraUp"),
		FLinearColor(Up.X, Up.Y, Up.Z, 0.0f));
}

// ── Raw data → FLinearColor helpers ────────────────────────────────

namespace
{
	/** Convert raw pixel bytes to an array of FLinearColor, handling different pixel formats. */
	bool ConvertRawToLinearColor(const TArray<uint8>& RawData, EPixelFormat Format,
		int32 Width, int32 Height, TArray<FLinearColor>& OutPixels)
	{
		const int32 PixelCount = Width * Height;
		if (PixelCount <= 0)
			return false;

		OutPixels.SetNumUninitialized(PixelCount);

		switch (Format)
		{
			case PF_B8G8R8A8:
			{
				const int32 Expected = PixelCount * 4;
				if (RawData.Num() < Expected)
					return false;
				const uint8* Bytes = RawData.GetData();
				for (int32 i = 0; i < PixelCount; ++i)
				{
					OutPixels[i] = FLinearColor(
						Bytes[i * 4 + 2] / 255.0f,	// R (stored as BGRA)
						Bytes[i * 4 + 1] / 255.0f,	// G
						Bytes[i * 4 + 0] / 255.0f,	// B
						Bytes[i * 4 + 3] / 255.0f); // A
				}
				return true;
			}
			case PF_R32_FLOAT:
			{
				const int32 Expected = PixelCount * static_cast<int32>(sizeof(float));
				if (RawData.Num() < Expected)
					return false;
				const uint8* Src = RawData.GetData();
				for (int32 i = 0; i < PixelCount; ++i)
				{
					float Val;
					FMemory::Memcpy(&Val, Src + i * sizeof(float), sizeof(float));
					OutPixels[i] = FLinearColor(Val, 0.0f, 0.0f, 1.0f);
				}
				return true;
			}
			case PF_G32R32F:
			{
				const int32 Expected = PixelCount * static_cast<int32>(sizeof(float)) * 2;
				if (RawData.Num() < Expected)
					return false;
				const uint8* Src = RawData.GetData();
				for (int32 i = 0; i < PixelCount; ++i)
				{
					float R, G;
					FMemory::Memcpy(&R, Src + i * 2 * sizeof(float), sizeof(float));
					FMemory::Memcpy(&G, Src + (i * 2 + 1) * sizeof(float), sizeof(float));
					OutPixels[i] = FLinearColor(R, G, 0.0f, 1.0f);
				}
				return true;
			}
			case PF_A32B32G32R32F:
			{
				const int32 Expected = PixelCount * static_cast<int32>(sizeof(float)) * 4;
				if (RawData.Num() < Expected)
					return false;
				const uint8* Src = RawData.GetData();
				for (int32 i = 0; i < PixelCount; ++i)
				{
					FMemory::Memcpy(&OutPixels[i], Src + i * sizeof(FLinearColor), sizeof(FLinearColor));
				}
				return true;
			}
			case PF_G16:
			{
				// uint16 depth (typically millimeters). Store raw mm value as float in .R
				const int32 Expected = PixelCount * 2;
				if (RawData.Num() < Expected)
					return false;
				const uint8* Src = RawData.GetData();
				for (int32 i = 0; i < PixelCount; ++i)
				{
					uint16 Val;
					FMemory::Memcpy(&Val, Src + i * sizeof(uint16), sizeof(uint16));
					OutPixels[i] = FLinearColor(static_cast<float>(Val), 0.0f, 0.0f, 1.0f);
				}
				return true;
			}
			default:
				return false;
		}
	}
} // namespace

void URammsCameraProjectorComponent::EnsurePGMCreated()
{
	if (ProcMeshComponent)
		return; // already created

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		UE_LOG(LogRammsPGM, Warning, TEXT("EnsurePGMCreated: no owner actor, cannot create ProcMeshComponent"));
		return;
	}

	FName MeshName = MakeUniqueObjectName(Owner, UProceduralMeshComponent::StaticClass(), TEXT("PGMProceduralMesh"));
	ProcMeshComponent = NewObject<UProceduralMeshComponent>(Owner, MeshName);
	ProcMeshComponent->bUseAsyncCooking = false; // sync so mesh is visible immediately
	Owner->AddInstanceComponent(ProcMeshComponent);
	ProcMeshComponent->SetupAttachment(this);
	ProcMeshComponent->RegisterComponent();
	ProcMeshComponent->SetVisibility(false);

	// Custom depth / stencil for post-process highlighting
	if (bPGMRenderCustomDepth)
	{
		ProcMeshComponent->SetRenderCustomDepth(true);
		ProcMeshComponent->SetCustomDepthStencilValue(FMath::Clamp(PGMCustomStencilValue, 0, 255));
	}

	if (PGMMaterial)
	{
		ProcMeshComponent->SetMaterial(0, PGMMaterial);
	}

	ApplyDepthViewFlags();

	UE_LOG(LogRammsPGM, Log, TEXT("EnsurePGMCreated: ProcMeshComponent created on '%s'"), *Owner->GetName());
}

void URammsCameraProjectorComponent::MaybeUpdatePGM()
{
	if (!bEnablePGM)
		return;

	if (UsesGPUPath())
	{
		// GPU path: only needs depth + color textures (no raw data). The point cloud has no CPU path.
		if (CurrentDepthTexture && CurrentColorTexture)
		{
			UpdatePGM_GPU();
		}
	}
	else
	{
		// CPU path: needs both raw data buffers updated since last PGM
		if (LastColorTimestamp > LastPGMTimestamp && LastDepthTimestamp > LastPGMTimestamp)
		{
			UpdatePGM_CPU();
		}
	}
}

// ── GPU PGM Path ──────────────────────────────────────────────────

void URammsCameraProjectorComponent::BuildPGMGrid(int32 GridW, int32 GridH, int32 Stride, int32 DepthW, int32 DepthH)
{
	EnsurePGMCreated();
	if (!ProcMeshComponent)
		return;

	const int32 NumVerts = GridW * GridH;
	const int32 NumQuads = (GridW - 1) * (GridH - 1);

	TArray<FVector>			 Vertices;
	TArray<int32>			 Triangles;
	TArray<FVector>			 Normals;
	TArray<FVector2D>		 UV0;
	TArray<FLinearColor>	 VertexColors;
	TArray<FProcMeshTangent> Tangents;

	Vertices.Reserve(NumVerts);
	UV0.Reserve(NumVerts);
	Triangles.Reserve(NumQuads * 6);

	// Generate flat grid with UVs mapping to depth texture coords
	for (int32 y = 0; y < GridH; ++y)
	{
		for (int32 x = 0; x < GridW; ++x)
		{
			// The sampled depth pixel's centre (pixel x * Stride): the shader reads exactly that texel.
			float U = (static_cast<float>(x * Stride) + 0.5f) / static_cast<float>(DepthW);
			float V = (static_cast<float>(y * Stride) + 0.5f) / static_cast<float>(DepthH);

			// Place vertices at origin — WPO will move them
			Vertices.Add(FVector::ZeroVector);
			UV0.Add(FVector2D(U, V));
		}
	}

	// Generate full grid triangles (all quads, material handles validity)
	for (int32 y = 0; y < GridH - 1; ++y)
	{
		for (int32 x = 0; x < GridW - 1; ++x)
		{
			int32 i0 = y * GridW + x;
			int32 i1 = y * GridW + (x + 1);
			int32 i2 = (y + 1) * GridW + x;
			int32 i3 = (y + 1) * GridW + (x + 1);

			// Two CCW triangles per quad
			Triangles.Add(i0);
			Triangles.Add(i2);
			Triangles.Add(i1);

			Triangles.Add(i1);
			Triangles.Add(i2);
			Triangles.Add(i3);
		}
	}

	Normals.Init(FVector(1, 0, 0), NumVerts);

	// Add two sentinel vertices at bounds extremes (not referenced by any triangle).
	// All real vertices are at origin (WPO moves them), which produces zero-size
	// bounds and immediate frustum culling. These sentinels force a large bounding
	// box so the mesh survives culling while WPO displaces the actual geometry.
	// Generous, not tied to MaxDepthCM: the farthest depth can be raised later without a rebuild.
	float Extent = FMath::Max(MaxDepthCM, 2500.0f) * 2.0f;
	Vertices.Add(FVector(-Extent, -Extent, -Extent));
	Vertices.Add(FVector(Extent, Extent, Extent));
	UV0.Add(FVector2D(0, 0));
	UV0.Add(FVector2D(0, 0));
	Normals.Add(FVector(1, 0, 0));
	Normals.Add(FVector(1, 0, 0));

	ProcMeshComponent->ClearAllMeshSections();
	ProcMeshComponent->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UV0, VertexColors, Tangents, false);

	LastGridDecimation = Decimation;
	LastGridDepthW = GridW;
	LastGridDepthH = GridH;

	UE_LOG(LogRammsPGM, Log,
		TEXT("BuildPGMGrid: %dx%d grid (%d verts, %d tris)"),
		GridW, GridH, NumVerts, NumQuads * 2);
}

void URammsCameraProjectorComponent::BuildPointGrid(int32 GridW, int32 GridH, int32 Stride, int32 DepthW, int32 DepthH)
{
	EnsurePGMCreated();
	if (!ProcMeshComponent)
		return;

	const int32 NumPoints = GridW * GridH;
	const int32 NumVerts = NumPoints * 4;

	// Every vertex sits at the origin; the material's WPO puts it at its point's corner.
	TArray<FVector>			 Vertices;
	TArray<FVector>			 Normals;
	TArray<int32>			 Triangles;
	TArray<FVector2D>		 UV0;
	TArray<FVector2D>		 UV1;
	TArray<FVector2D>		 NoUVs;
	TArray<FLinearColor>	 NoColors;
	TArray<FProcMeshTangent> NoTangents;

	Vertices.Init(FVector::ZeroVector, NumVerts + 2);
	Normals.Init(FVector(-1, 0, 0), NumVerts + 2);
	UV0.Reserve(NumVerts + 2);
	UV1.Reserve(NumVerts + 2);
	Triangles.Reserve(NumPoints * 6);

	static const FVector2D Corners[4] = { FVector2D(-1, -1), FVector2D(1, -1), FVector2D(-1, 1), FVector2D(1, 1) };
	for (int32 y = 0; y < GridH; ++y)
	{
		// The sampled pixel's centre, so the material reads exactly that texel.
		const double V = (y * Stride + 0.5) / static_cast<double>(DepthH);
		for (int32 x = 0; x < GridW; ++x)
		{
			const double U = (x * Stride + 0.5) / static_cast<double>(DepthW);
			const int32	 Base = UV0.Num();
			for (const FVector2D& Corner : Corners)
			{
				UV0.Add(FVector2D(U, V));
				UV1.Add(Corner);
			}
			Triangles.Append({ Base, Base + 2, Base + 1, Base + 1, Base + 2, Base + 3 });
		}
	}

	// Two sentinels, referenced by no triangle, for bounds the WPO points stay inside (see BuildPGMGrid).
	const float Extent = FMath::Max(MaxDepthCM, 2500.0f) * 2.0f;
	Vertices[NumVerts] = FVector(-Extent, -Extent, -Extent);
	Vertices[NumVerts + 1] = FVector(Extent, Extent, Extent);
	UV0.Append({ FVector2D::ZeroVector, FVector2D::ZeroVector });
	UV1.Append({ FVector2D::ZeroVector, FVector2D::ZeroVector });

	ProcMeshComponent->ClearAllMeshSections();
	ProcMeshComponent->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UV0, UV1, NoUVs, NoUVs, NoColors, NoTangents, false);
	++GridVersion;

	LastGridDepthW = GridW;
	LastGridDepthH = GridH;

	UE_LOG(LogRammsPGM, Log, TEXT("BuildPointGrid: %dx%d points (every %d px of %dx%d depth, %d verts)"),
		GridW, GridH, Stride, DepthW, DepthH, NumVerts);
}

void URammsCameraProjectorComponent::UpdatePGMMaterialParams()
{
	if (!PGMMaterialInstance)
		return;

	// Depth texture
	if (CurrentDepthTexture)
	{
		PGMMaterialInstance->SetTextureParameterValue(FName("DepthTexture"), CurrentDepthTexture);
	}

	// RGB texture
	if (CurrentColorTexture)
	{
		PGMMaterialInstance->SetTextureParameterValue(FName("CameraTexture"), CurrentColorTexture);
	}

	// Intrinsics (depth camera, adjusted for depth texture resolution)
	float Fx = FocalLengthX;
	float Fy = FocalLengthY;
	float Cx = PrincipalPointX;
	float Cy = PrincipalPointY;

	if (ImageWidth > 0 && ImageHeight > 0 && DepthFrameWidth > 0 && DepthFrameHeight > 0)
	{
		float ScaleX = static_cast<float>(DepthFrameWidth) / static_cast<float>(ImageWidth);
		float ScaleY = static_cast<float>(DepthFrameHeight) / static_cast<float>(ImageHeight);
		Fx *= ScaleX;
		Fy *= ScaleY;
		// Pixel centres: pixel x covers [x - 0.5, x + 0.5] in both images.
		Cx = (Cx + 0.5f) * ScaleX - 0.5f;
		Cy = (Cy + 0.5f) * ScaleY - 0.5f;
	}

	PGMMaterialInstance->SetVectorParameterValue(
		FName("PGMIntrinsics"),
		FLinearColor(Fx, Fy, Cx, Cy));

	PGMMaterialInstance->SetVectorParameterValue(
		FName("PGMImageSize"),
		FLinearColor(
			static_cast<float>(ColorFrameWidth > 0 ? ColorFrameWidth : ImageWidth),
			static_cast<float>(ColorFrameHeight > 0 ? ColorFrameHeight : ImageHeight),
			static_cast<float>(DepthFrameWidth),
			static_cast<float>(DepthFrameHeight)));

	PGMMaterialInstance->SetVectorParameterValue(
		FName("PGMDepthConfig"),
		FLinearColor(DepthScaleToCM, MinDepthCM, MaxDepthCM, MaxEdgeStretchCM));

	// G16 (uint16) textures are normalized to [0,1] by the GPU when sampled.
	// Multiply by 65535 to recover the raw integer value before applying DepthScaleToCM.
	// Use DetectedDepthFormat (set from stream info) as the primary source;
	// fall back to DepthPixelFormat (set when raw data is provided).
	const float DepthUnnormalize = GetDepthUnnormalize();
	PGMMaterialInstance->SetScalarParameterValue(
		FName("PGMDepthUnnormalize"), DepthUnnormalize);

	PGMMaterialInstance->SetVectorParameterValue(
		FName("PGMParallax"),
		FLinearColor(SensorBaselineY, FocalLengthX, FocalLengthY, 0.0f));

	// Color camera principal point + focal lengths for parallax UV correction.
	// Without these the material would assume cx=0.5*colorW, cy=0.5*colorH.
	PGMMaterialInstance->SetVectorParameterValue(
		FName("PGMColorIntrinsics"),
		FLinearColor(FocalLengthX, FocalLengthY, PrincipalPointX, PrincipalPointY));

	// Point cloud: size, shape, colour. Harmless on the mesh material, which has no such parameters.
	PGMMaterialInstance->SetVectorParameterValue(
		FName("PointSize"),
		FLinearColor(FMath::Max(0.01f, PointCloud.SizeCM), FMath::Max(0.0f, PointCloud.MinPixels),
			PointCloud.bRound ? 1.0f : 0.0f, static_cast<float>(PointCloud.ColorMode)));
	PGMMaterialInstance->SetVectorParameterValue(FName("PointSolidColor"), PointCloud.SolidColor);
	// The fade (start, end; end 0 for none) and the growth with distance, all from the depth camera.
	const bool bFade = PointCloud.FadeStartCM > 0.0f && PointCloud.FadeEndCM > PointCloud.FadeStartCM;
	PGMMaterialInstance->SetVectorParameterValue(
		FName("PointDistance"),
		FLinearColor(bFade ? PointCloud.FadeStartCM : 0.0f, bFade ? PointCloud.FadeEndCM : 0.0f,
			FMath::Max(0.0f, PointCloud.DistanceScale), FMath::Max(1.0f, PointCloud.ReferenceDistanceCM)));
	// The height ramp is above the robot (the owning actor's origin), so it holds wherever it drives.
	const float OriginZ = GetOwner() ? static_cast<float>(GetOwner()->GetActorLocation().Z) : 0.0f;
	PGMMaterialInstance->SetVectorParameterValue(
		FName("PointColorRange"),
		FLinearColor(MinDepthCM, MaxDepthCM, OriginZ + PointCloud.HeightMinCM, OriginZ + PointCloud.HeightMaxCM));

	// Grid step: the UV distance between neighbouring grid vertices, Stride pixels.
	const int32 Stride = FMath::Max(1, IsPointCloud() ? PointCloud.Decimation : Decimation);
	// Splats: overlap, the grid step in pixels (each disc reaches to its neighbours), sharpness, on the surface.
	PGMMaterialInstance->SetVectorParameterValue(FName("PointSplat"),
		FLinearColor(FMath::Max(0.5f, PointCloud.SplatOverlap), static_cast<float>(Stride), FMath::Max(0.1f, PointCloud.SplatSharpness),
			PointCloud.bSplatsFollowSurface ? 1.0f : 0.0f));
	if (DepthFrameWidth > 0 && DepthFrameHeight > 0)
	{
		PGMMaterialInstance->SetVectorParameterValue(
			FName("PGMGridStep"),
			FLinearColor(
				static_cast<float>(Stride) / static_cast<float>(DepthFrameWidth),
				static_cast<float>(Stride) / static_cast<float>(DepthFrameHeight),
				0.0f, 0.0f));
	}
}

void URammsCameraProjectorComponent::UpdatePGM_GPU()
{
	if (!bEnablePGM)
	{
		HideSplatHistory();
		if (ProcMeshComponent)
			ProcMeshComponent->SetVisibility(false);
		return;
	}

	if (!CurrentDepthTexture || !CurrentColorTexture)
	{
		UE_LOG(LogRammsPGM, Verbose, TEXT("UpdatePGM_GPU: waiting for textures (depth=%s, color=%s)"),
			CurrentDepthTexture ? TEXT("yes") : TEXT("no"),
			CurrentColorTexture ? TEXT("yes") : TEXT("no"));
		return;
	}

	UMaterialInterface* ViewMaterial = GetDepthViewMaterial();
	if (!ViewMaterial)
	{
		UE_LOG(LogRammsPGM, Warning, TEXT("UpdatePGM_GPU: %s is not set — assign your WPO material"),
			DepthRenderStyle == ERammsDepthRenderStyle::Splats ? TEXT("SplatMaterial") : (IsPointCloud() ? TEXT("PointCloudMaterial") : TEXT("PGMMaterial")));
		return;
	}

	// Sync check: skip if color/depth frames are too far apart in time
	if (SyncThresholdMS > 0.0f && LastColorTimestamp > 0 && LastDepthTimestamp > 0)
	{
		// FDateTime ticks: 100 ns, so 10,000 to a millisecond.
		double DeltaMS = FMath::Abs(static_cast<double>(LastColorTimestamp - LastDepthTimestamp)) / 10000.0;
		if (DeltaMS > SyncThresholdMS)
		{
			UE_LOG(LogRammsPGM, Verbose,
				TEXT("UpdatePGM_GPU: frames out of sync (%.1f ms > %.1f ms threshold), skipping"),
				DeltaMS, SyncThresholdMS);
			return;
		}
	}

	// Determine depth texture dimensions
	int32 DepthW = DepthFrameWidth;
	int32 DepthH = DepthFrameHeight;

	// If no raw data dimensions were set, try to get from texture
	if (DepthW <= 0 || DepthH <= 0)
	{
		if (UTexture2D* Tex2D = Cast<UTexture2D>(CurrentDepthTexture.Get()))
		{
			DepthW = Tex2D->GetSizeX();
			DepthH = Tex2D->GetSizeY();
		}
		else if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(CurrentDepthTexture.Get()))
		{
			DepthW = RT->SizeX;
			DepthH = RT->SizeY;
		}

		if (DepthW > 0 && DepthH > 0)
		{
			DepthFrameWidth = DepthW;
			DepthFrameHeight = DepthH;
		}
	}

	if (DepthW <= 0 || DepthH <= 0)
	{
		UE_LOG(LogRammsPGM, Warning, TEXT("UpdatePGM_GPU: cannot determine depth texture size"));
		return;
	}

	// Similarly for color dimensions
	if (ColorFrameWidth <= 0 || ColorFrameHeight <= 0)
	{
		if (UTexture2D* Tex2D = Cast<UTexture2D>(CurrentColorTexture.Get()))
		{
			ColorFrameWidth = Tex2D->GetSizeX();
			ColorFrameHeight = Tex2D->GetSizeY();
		}
		else if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(CurrentColorTexture.Get()))
		{
			ColorFrameWidth = RT->SizeX;
			ColorFrameHeight = RT->SizeY;
		}
	}

	int32 Stride = FMath::Max(1, IsPointCloud() ? PointCloud.Decimation : Decimation);
	// Compute grid size so that vertices land on integer stride steps:
	// grid index (0..GridW-1) maps to pixel x = index * Stride, similarly for y.
	int32 GridW = (DepthW - 1) / Stride + 1;
	int32 GridH = (DepthH - 1) / Stride + 1;

	if (GridW < 2 || GridH < 2)
	{
		UE_LOG(LogRammsPGM, Warning,
			TEXT("UpdatePGM_GPU: grid too small (%dx%d) with decimation %d on %dx%d depth"),
			GridW, GridH, Decimation, DepthW, DepthH);
		return;
	}

	EnsurePGMCreated();

	// Rebuild grid mesh only if the style, decimation or resolution changed
	if (Stride != LastGridDecimation || GridW != LastGridDepthW || GridH != LastGridDepthH || DepthRenderStyle != LastGridStyle
		|| DepthW != LastGridSourceW || DepthH != LastGridSourceH)
	{
		if (IsPointCloud())
		{
			BuildPointGrid(GridW, GridH, Stride, DepthW, DepthH);
		}
		else
		{
			BuildPGMGrid(GridW, GridH, Stride, DepthW, DepthH);
		}
		LastGridDecimation = Stride;
		LastGridStyle = DepthRenderStyle;
		LastGridSourceW = DepthW;
		LastGridSourceH = DepthH;
	}

	// Create / update MID
	if (!PGMMaterialInstance || PGMMaterialInstance->Parent != ViewMaterial)
	{
		PGMMaterialInstance = UMaterialInstanceDynamic::Create(ViewMaterial, this);
	}
	ProcMeshComponent->SetMaterial(0, PGMMaterialInstance.Get());

	// Push per-frame parameters (textures + intrinsics)
	UpdatePGMMaterialParams();
	UpdateSplatHistory();

	ProcMeshComponent->SetVisibility(bProjectionEnabled && bEnablePGM);

	UE_LOG(LogRammsPGM, Verbose,
		TEXT("UpdatePGM_GPU: grid=%dx%d, depth=%dx%d, color=%dx%d, intrinsics=(%.1f,%.1f,%.1f,%.1f), depthScale=%.4f, visible=%s"),
		LastGridDepthW, LastGridDepthH,
		DepthFrameWidth, DepthFrameHeight,
		ColorFrameWidth, ColorFrameHeight,
		FocalLengthX, FocalLengthY, PrincipalPointX, PrincipalPointY,
		DepthScaleToCM,
		(bProjectionEnabled && bEnablePGM) ? TEXT("yes") : TEXT("no"));

	LastPGMTimestamp = FMath::Max(LastColorTimestamp, LastDepthTimestamp);
}

// ── CPU PGM Path (legacy fallback) ───────────────────────────────

void URammsCameraProjectorComponent::UpdatePGM_CPU()
{
	if (!bEnablePGM)
	{
		if (ProcMeshComponent)
			ProcMeshComponent->SetVisibility(false);
		return;
	}

	// Require both raw data buffers
	if (DepthRawData.Num() == 0 || ColorRawData.Num() == 0)
	{
		UE_LOG(LogRammsPGM, Log,
			TEXT("UpdatePGM: waiting for raw data (color=%d bytes, depth=%d bytes)"),
			ColorRawData.Num(), DepthRawData.Num());
		return;
	}

	// Check for sync — only enforce if we have real timestamps from both streams
	if (LastColorTimestamp != 0 && LastDepthTimestamp != 0)
	{
		int64 DeltaTicks = FMath::Abs(LastColorTimestamp - LastDepthTimestamp);
		// FDateTime ticks are 100-nanosecond intervals → divide by 10000 for milliseconds
		float DeltaMS = static_cast<float>(DeltaTicks) / 10000.0f;

		if (DeltaMS > SyncThresholdMS)
		{
			UE_LOG(LogRammsPGM, Verbose,
				TEXT("UpdatePGM: frames out of sync (%.1f ms > %.1f ms threshold), skipping"),
				DeltaMS, SyncThresholdMS);
			return;
		}
	}

	EnsurePGMCreated();

	if (!ProcMeshComponent)
	{
		UE_LOG(LogRammsPGM, Error, TEXT("UpdatePGM: ProcMeshComponent is null after EnsurePGMCreated"));
		return;
	}

	// Convert raw data to FLinearColor arrays using format-aware conversion
	TArray<FLinearColor> ColorPixels;
	TArray<FLinearColor> DepthPixels;

	if (!ConvertRawToLinearColor(ColorRawData, ColorPixelFormat, ColorFrameWidth, ColorFrameHeight, ColorPixels))
	{
		UE_LOG(LogRammsPGM, Warning,
			TEXT("UpdatePGM: failed to convert color data (fmt=%d, %dx%d, %d bytes)"),
			static_cast<int32>(ColorPixelFormat), ColorFrameWidth, ColorFrameHeight, ColorRawData.Num());
		return;
	}
	if (!ConvertRawToLinearColor(DepthRawData, DepthPixelFormat, DepthFrameWidth, DepthFrameHeight, DepthPixels))
	{
		UE_LOG(LogRammsPGM, Warning,
			TEXT("UpdatePGM: failed to convert depth data (fmt=%d, %dx%d, %d bytes)"),
			static_cast<int32>(DepthPixelFormat), DepthFrameWidth, DepthFrameHeight, DepthRawData.Num());
		return;
	}

	const int32 DepthW = DepthFrameWidth;
	const int32 DepthH = DepthFrameHeight;
	const int32 ColorW = ColorFrameWidth;
	const int32 ColorH = ColorFrameHeight;

	UE_LOG(LogRammsPGM, Verbose,
		TEXT("UpdatePGM: color=%dx%d (%d px), depth=%dx%d (%d px)"),
		ColorW, ColorH, ColorPixels.Num(), DepthW, DepthH, DepthPixels.Num());

	// Sample depth range for diagnostics (first update only)
	if (LastPGMTimestamp == 0)
	{
		float MinD = FLT_MAX, MaxD = -FLT_MAX, SumD = 0;
		int32 ValidCount = 0;
		for (int32 i = 0; i < DepthPixels.Num(); ++i)
		{
			float D = DepthPixels[i].R;
			if (D > 0.0f)
			{
				MinD = FMath::Min(MinD, D);
				MaxD = FMath::Max(MaxD, D);
				SumD += D;
				++ValidCount;
			}
		}
		UE_LOG(LogRammsPGM, Log,
			TEXT("UpdatePGM depth diagnostics: raw range [%.4f, %.4f], mean=%.4f, validPx=%d/%d, DepthScaleToCM=%.4f → cm range [%.1f, %.1f]"),
			MinD, MaxD, ValidCount > 0 ? SumD / ValidCount : 0.0f,
			ValidCount, DepthPixels.Num(), DepthScaleToCM,
			MinD * DepthScaleToCM, MaxD * DepthScaleToCM);
		UE_LOG(LogRammsPGM, Log,
			TEXT("UpdatePGM intrinsics: fx=%.1f fy=%.1f cx=%.1f cy=%.1f, image=%dx%d, depthFmt=%d, colorFmt=%d"),
			FocalLengthX, FocalLengthY, PrincipalPointX, PrincipalPointY,
			ImageWidth, ImageHeight,
			static_cast<int32>(DepthPixelFormat), static_cast<int32>(ColorPixelFormat));
	}

	if (DepthW <= 0 || DepthH <= 0 || DepthPixels.Num() < (DepthW * DepthH))
	{
		UE_LOG(LogRammsPGM, Warning, TEXT("UpdatePGM: depth data invalid (%dx%d, %d pixels)"), DepthW, DepthH, DepthPixels.Num());
		return;
	}

	// Porting deprojection logic from PGM_Display.cpp
	TArray<FVector>			 Vertices;
	TArray<int32>			 Triangles;
	TArray<FVector>			 Normals;
	TArray<FVector2D>		 UV0;
	TArray<FLinearColor>	 VertexColors;
	TArray<FProcMeshTangent> Tangents;

	int32 Stride = FMath::Max(1, Decimation);
	int32 GridWidth = DepthW / Stride;
	int32 GridHeight = DepthH / Stride;

	// Flat grid-to-vertex index (INDEX_NONE = no vertex at this grid cell)
	TArray<int32> GridToVertex;
	GridToVertex.SetNumUninitialized(GridWidth * GridHeight);
	FMemory::Memset(GridToVertex.GetData(), 0xFF, GridToVertex.Num() * sizeof(int32)); // INDEX_NONE = -1

	float Fx = FocalLengthX;
	float Fy = FocalLengthY;
	float Cx = PrincipalPointX;
	float Cy = PrincipalPointY;

	// Adjust intrinsics if depth texture resolution differs from calibrated resolution
	float DepthScaleX = (float)DepthW / (float)ImageWidth;
	float DepthScaleY = (float)DepthH / (float)ImageHeight;
	Fx *= DepthScaleX;
	Fy *= DepthScaleY;
	Cx *= DepthScaleX;
	Cy *= DepthScaleY;

	// 1. Generate Vertices
	for (int32 y = 0; y < GridHeight; ++y)
	{
		for (int32 x = 0; x < GridWidth; ++x)
		{
			int32 SrcX = x * Stride;
			int32 SrcY = y * Stride;
			int32 Index = (SrcY * DepthW) + SrcX;

			float Z = DepthPixels[Index].R * DepthScaleToCM;

			if (Z < MinDepthCM || Z > MaxDepthCM)
				continue;

			// Deprojection math (Unreal space)
			float X_cam = Z;
			float Y_cam = ((SrcX - Cx) * Z) / Fx;
			float Z_cam = ((Cy - SrcY) * Z) / Fy;

			// Parallax Color Sampling
			float Y_rgb_world = Y_cam - SensorBaselineY;

			int32 u_color = FMath::RoundToInt(((Y_rgb_world * FocalLengthX) / X_cam) + PrincipalPointX);
			int32 v_color = FMath::RoundToInt(PrincipalPointY - ((Z_cam * FocalLengthY) / X_cam));

			u_color = FMath::Clamp(u_color, 0, ColorW - 1);
			v_color = FMath::Clamp(v_color, 0, ColorH - 1);
			FLinearColor SampledColor = ColorPixels[(v_color * ColorW) + u_color];

			GridToVertex[y * GridWidth + x] = Vertices.Num();
			Vertices.Add(FVector(X_cam, Y_cam, Z_cam));
			VertexColors.Add(SampledColor);
			// UV0 = parallax-corrected RGB texture coords (for material texture sampling)
			UV0.Add(FVector2D(static_cast<float>(u_color) / static_cast<float>(ColorW),
				static_cast<float>(v_color) / static_cast<float>(ColorH)));
		}
	}

	// 2. Generate Triangles (Connecting the projective grid)
	for (int32 y = 0; y < GridHeight - 1; ++y)
	{
		for (int32 x = 0; x < GridWidth - 1; ++x)
		{
			const int32 i0 = GridToVertex[y * GridWidth + x];
			const int32 i1 = GridToVertex[y * GridWidth + (x + 1)];
			const int32 i2 = GridToVertex[(y + 1) * GridWidth + x];
			const int32 i3 = GridToVertex[(y + 1) * GridWidth + (x + 1)];

			if (i0 == INDEX_NONE || i1 == INDEX_NONE || i2 == INDEX_NONE || i3 == INDEX_NONE)
				continue;

			const FVector& p0 = Vertices[i0];
			const FVector& p1 = Vertices[i1];
			const FVector& p2 = Vertices[i2];
			const FVector& p3 = Vertices[i3];

			if (FVector::Dist(p0, p1) < MaxEdgeStretchCM && FVector::Dist(p0, p2) < MaxEdgeStretchCM && FVector::Dist(p1, p3) < MaxEdgeStretchCM && FVector::Dist(p2, p3) < MaxEdgeStretchCM)
			{
				Triangles.Add(i0);
				Triangles.Add(i2);
				Triangles.Add(i1);

				Triangles.Add(i1);
				Triangles.Add(i2);
				Triangles.Add(i3);
			}
		}
	}

	Normals.Init(FVector(1, 0, 0), Vertices.Num());

	UE_LOG(LogRammsPGM, Log,
		TEXT("UpdatePGM: generated %d vertices, %d triangles (grid %dx%d, stride %d)"),
		Vertices.Num(), Triangles.Num() / 3, GridWidth, GridHeight, Stride);

	ProcMeshComponent->ClearAllMeshSections();
	if (Vertices.Num() > 0 && Triangles.Num() > 0)
	{
		ProcMeshComponent->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UV0, VertexColors, Tangents, false);
		ProcMeshComponent->SetVisibility(bProjectionEnabled && bEnablePGM);

		if (PGMMaterial)
		{
			if (!PGMMaterialInstance || PGMMaterialInstance->Parent != PGMMaterial)
			{
				PGMMaterialInstance = UMaterialInstanceDynamic::Create(PGMMaterial, this);
			}
			if (PGMMaterialInstance && CurrentColorTexture)
			{
				PGMMaterialInstance->SetTextureParameterValue(FName("CameraTexture"), CurrentColorTexture);
			}
			ProcMeshComponent->SetMaterial(0, PGMMaterialInstance ? static_cast<UMaterialInterface*>(PGMMaterialInstance.Get()) : PGMMaterial.Get());
		}
	}
	else
	{
		UE_LOG(LogRammsPGM, Warning,
			TEXT("UpdatePGM: no geometry produced — check MinDepthCM (%.0f), MaxDepthCM (%.0f), DepthScaleToCM (%.4f)"),
			MinDepthCM, MaxDepthCM, DepthScaleToCM);
	}

	LastPGMTimestamp = FMath::Max(LastColorTimestamp, LastDepthTimestamp);
}

// ── GPU Readback Fallback ─────────────────────────────────────────

bool URammsCameraProjectorComponent::TryReadTextureToRawData(
	UTexture*	   Texture,
	TArray<uint8>& OutRawData, EPixelFormat& OutFormat,
	int32& OutWidth, int32& OutHeight)
{
	if (!Texture)
		return false;

	// --- UTextureRenderTarget2D (scene capture render targets) ---
	if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(Texture))
	{
		FTextureRenderTargetResource* RTResource = RT->GameThread_GetRenderTargetResource();
		if (!RTResource)
			return false;

		OutWidth = RT->SizeX;
		OutHeight = RT->SizeY;
		const EPixelFormat RTFormat = RT->GetFormat();

		// Float formats: use ReadLinearColorPixels for full precision (depth data)
		if (RTFormat == PF_FloatRGBA || RTFormat == PF_R32_FLOAT || RTFormat == PF_R16F || RTFormat == PF_A32B32G32R32F || RTFormat == PF_G32R32F)
		{
			TArray<FLinearColor> Pixels;
			if (RTResource->ReadLinearColorPixels(Pixels))
			{
				OutFormat = PF_A32B32G32R32F;
				OutRawData.SetNumUninitialized(Pixels.Num() * sizeof(FLinearColor));
				FMemory::Memcpy(OutRawData.GetData(), Pixels.GetData(), OutRawData.Num());
				return true;
			}
		}

		// Standard 8-bit formats
		TArray<FColor> Pixels;
		if (RTResource->ReadPixels(Pixels))
		{
			OutFormat = PF_B8G8R8A8;
			OutRawData.SetNumUninitialized(Pixels.Num() * 4);
			FMemory::Memcpy(OutRawData.GetData(), Pixels.GetData(), OutRawData.Num());
			return true;
		}
		return false;
	}

	// --- UTexture2D (streaming sink textures) ---
	if (UTexture2D* Tex2D = Cast<UTexture2D>(Texture))
	{
		OutFormat = Tex2D->GetPixelFormat();
		OutWidth = Tex2D->GetSizeX();
		OutHeight = Tex2D->GetSizeY();

		if (Tex2D->GetPlatformData() && Tex2D->GetPlatformData()->Mips.Num() > 0)
		{
			FTexture2DMipMap& Mip = Tex2D->GetPlatformData()->Mips[0];
			const int64		  BulkSize = Mip.BulkData.GetBulkDataSize();
			if (BulkSize > 0)
			{
				const void* Ptr = Mip.BulkData.Lock(LOCK_READ_ONLY);
				if (Ptr)
				{
					OutRawData.SetNumUninitialized(static_cast<int32>(BulkSize));
					FMemory::Memcpy(OutRawData.GetData(), Ptr, BulkSize);
					Mip.BulkData.Unlock();
					return true;
				}
				Mip.BulkData.Unlock();
			}
		}
		return false;
	}

	return false;
}

// ── Public API ─────────────────────────────────────────────────────

void URammsCameraProjectorComponent::SetCameraTexture(UTexture* Texture)
{
	EnsureDecalCreated();
	if (MaterialInstance)
	{
		MaterialInstance->SetTextureParameterValue(FName("CameraTexture"), Texture);
	}

	// Legacy: Just treat this as a color frame with current timestamp
	SetColorTexture(Texture, FDateTime::UtcNow().GetTicks());
}

void URammsCameraProjectorComponent::SetColorTexture(UTexture* Texture, int64 Timestamp)
{
	if (!Texture)
		return;

	CurrentColorTexture = Texture;
	LastColorTimestamp = Timestamp;

	if (MaterialInstance)
	{
		MaterialInstance->SetTextureParameterValue(FName("CameraTexture"), Texture);
	}
	if (PGMMaterialInstance)
	{
		PGMMaterialInstance->SetTextureParameterValue(FName("CameraTexture"), Texture);
	}

	// CPU PGM path: GPU readback when no raw data was provided via SetColorTextureWithData
	if (bEnablePGM && !UsesGPUPath())
	{
		ColorRawData.Reset();
		if (!TryReadTextureToRawData(Texture, ColorRawData, ColorPixelFormat, ColorFrameWidth, ColorFrameHeight))
		{
			UE_LOG(LogRammsPGM, Warning, TEXT("SetColorTexture: GPU readback failed for PGM"));
		}
	}
	else if (UsesGPUPath())
	{
		// GPU path: just need texture dimensions for grid sizing
		if (UTexture2D* Tex2D = Cast<UTexture2D>(Texture))
		{
			ColorFrameWidth = Tex2D->GetSizeX();
			ColorFrameHeight = Tex2D->GetSizeY();
		}
		else if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(Texture))
		{
			ColorFrameWidth = RT->SizeX;
			ColorFrameHeight = RT->SizeY;
		}
	}

	MaybeUpdatePGM();
}

void URammsCameraProjectorComponent::SetColorTextureWithData(
	UTexture* Texture, int64 Timestamp,
	TConstArrayView<uint8> RawData, EPixelFormat Format, int32 Width, int32 Height)
{
	if (!Texture)
		return;

	CurrentColorTexture = Texture;
	LastColorTimestamp = Timestamp;
	ColorRawData.SetNumUninitialized(RawData.Num());
	FMemory::Memcpy(ColorRawData.GetData(), RawData.GetData(), RawData.Num());
	ColorPixelFormat = Format;
	ColorFrameWidth = Width;
	ColorFrameHeight = Height;

	if (MaterialInstance)
	{
		MaterialInstance->SetTextureParameterValue(FName("CameraTexture"), Texture);
	}
	if (PGMMaterialInstance)
	{
		PGMMaterialInstance->SetTextureParameterValue(FName("CameraTexture"), Texture);
	}

	MaybeUpdatePGM();
}

void URammsCameraProjectorComponent::SetDepthTexture(UTexture* Texture, int64 Timestamp)
{
	if (!Texture)
		return;

	CurrentDepthTexture = Texture;
	LastDepthTimestamp = Timestamp;

	// CPU PGM path: GPU readback when no raw data was provided
	if (bEnablePGM && !UsesGPUPath())
	{
		DepthRawData.Reset();
		if (!TryReadTextureToRawData(Texture, DepthRawData, DepthPixelFormat, DepthFrameWidth, DepthFrameHeight))
		{
			UE_LOG(LogRammsPGM, Warning, TEXT("SetDepthTexture: GPU readback failed for PGM"));
		}
	}
	else if (UsesGPUPath())
	{
		// GPU path: need texture dimensions and pixel format for grid sizing and unnormalization
		if (UTexture2D* Tex2D = Cast<UTexture2D>(Texture))
		{
			DepthFrameWidth = Tex2D->GetSizeX();
			DepthFrameHeight = Tex2D->GetSizeY();
			DepthPixelFormat = Tex2D->GetPixelFormat();
		}
		else if (UTextureRenderTarget2D* RT = Cast<UTextureRenderTarget2D>(Texture))
		{
			DepthFrameWidth = RT->SizeX;
			DepthFrameHeight = RT->SizeY;
		}
		CurrentDepthTexture = FillDepthGaps(Texture);
	}

	MaybeUpdatePGM();
}

static TAutoConsoleVariable<int32> CVarRammsDepthFill(
	TEXT("Ramms.DepthFill"), 1,
	TEXT("Fill the depth image's gaps for points and splats (PointCloud.DepthHoldFrames, DepthFillRadius). 0: off, to compare."));

bool URammsCameraProjectorComponent::CopyToTarget(UMaterialInstanceDynamic*& Copier, UTexture* Source,
	TObjectPtr<UTextureRenderTarget2D>& Target, int32 Width, int32 Height, ETextureRenderTargetFormat Format)
{
	UWorld* World = GetWorld();
	if (!World || !Source || !TextureCopyMaterial || Width <= 0 || Height <= 0)
	{
		return false;
	}
	if (!Target || Target->SizeX != Width || Target->SizeY != Height || Target->RenderTargetFormat != Format)
	{
		Target = NewObject<UTextureRenderTarget2D>(this);
		Target->RenderTargetFormat = Format;
		Target->ClearColor = FLinearColor::Black;
		Target->bAutoGenerateMips = false;
		Target->InitAutoFormat(Width, Height);
		Target->UpdateResourceImmediate(true);
	}
	if (!Copier)
	{
		Copier = UMaterialInstanceDynamic::Create(TextureCopyMaterial, this);
	}
	Copier->SetTextureParameterValue(FName("Source"), Source);
	Copier->SetVectorParameterValue(FName("SourceSize"), FLinearColor(static_cast<float>(Width), static_cast<float>(Height), 0.0f, 0.0f));
	UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, Target, Copier);
	return true;
}

void URammsCameraProjectorComponent::HideSplatHistory()
{
	for (UProceduralMeshComponent* Mesh : HistoryMeshes)
	{
		if (Mesh)
		{
			Mesh->SetVisibility(false);
		}
	}
}

void URammsCameraProjectorComponent::UpdateSplatHistory()
{
	const int32 Frames = DepthRenderStyle == ERammsDepthRenderStyle::Splats && TextureCopyMaterial && PGMMaterialInstance
		? FMath::Clamp(PointCloud.SplatHistoryFrames, 0, 4) : 0;
	AActor* Owner = GetOwner();
	if (Frames == 0 || !ProcMeshComponent || !Owner || !CurrentDepthTexture || !CurrentColorTexture)
	{
		HideSplatHistory();
		return;
	}
	const int32 Slots = Frames + 1;
	if (HistoryMeshes.Num() != Slots)
	{
		for (UProceduralMeshComponent* Mesh : HistoryMeshes)
		{
			if (Mesh)
			{
				Mesh->DestroyComponent();
			}
		}
		HistoryMeshes.SetNum(Slots);
		HistoryDepth.SetNum(Slots);
		HistoryColor.SetNum(Slots);
		HistoryInstances.SetNum(Slots);
		HistoryGrid.Init(0, Slots);
		HistoryHead = 0;
		for (int32 Slot = 0; Slot < Slots; ++Slot)
		{
			// Not attached: each stays where the camera was when its frame came in.
			UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Owner,
				MakeUniqueObjectName(Owner, UProceduralMeshComponent::StaticClass(), TEXT("SplatHistory")));
			Mesh->bUseAsyncCooking = false;
			Owner->AddInstanceComponent(Mesh);
			Mesh->RegisterComponent();
			Mesh->SetHiddenInSceneCapture(true);
			Mesh->SetCastShadow(false);
			Mesh->SetVisibility(false);
			HistoryMeshes[Slot] = Mesh;
		}
	}

	// A new depth frame: copy it, as it is now, into the next slot.
	if (LastDepthTimestamp != LastHistoryDepthTimestamp)
	{
		LastHistoryDepthTimestamp = LastDepthTimestamp;
		HistoryHead = (HistoryHead + 1) % Slots;
		const int32 Slot = HistoryHead;
		const int32 CW = ColorFrameWidth > 0 ? ColorFrameWidth : ImageWidth;
		const int32 CH = ColorFrameHeight > 0 ? ColorFrameHeight : ImageHeight;
		UMaterialInstanceDynamic* DepthCopier = CopyDepthInstance;
		UMaterialInstanceDynamic* ColorCopier = CopyColorInstance;
		const bool bCopied = CopyToTarget(DepthCopier, CurrentDepthTexture, HistoryDepth[Slot], DepthFrameWidth, DepthFrameHeight, RTF_RG32f)
			&& CopyToTarget(ColorCopier, CurrentColorTexture, HistoryColor[Slot], CW, CH, RTF_RGBA16f);
		CopyDepthInstance = DepthCopier;
		CopyColorInstance = ColorCopier;
		UProceduralMeshComponent* Mesh = HistoryMeshes[Slot];
		if (bCopied && Mesh)
		{
			if (HistoryGrid[Slot] != GridVersion)
			{
				if (FProcMeshSection* Grid = ProcMeshComponent->GetProcMeshSection(0))
				{
					Mesh->SetProcMeshSection(0, *Grid);
					HistoryGrid[Slot] = GridVersion;
				}
			}
			Mesh->SetWorldTransform(ProcMeshComponent->GetComponentTransform());
			const UMaterialInstanceDynamic* Instance = HistoryInstances[Slot];
			if (!Instance || Instance->Parent != PGMMaterialInstance->Parent)
			{
				HistoryInstances[Slot] = UMaterialInstanceDynamic::Create(PGMMaterialInstance->Parent, this);
			}
			UMaterialInstanceDynamic* Mid = HistoryInstances[Slot];
			Mid->CopyParameterOverrides(PGMMaterialInstance);
			Mid->SetTextureParameterValue(FName("DepthTexture"), HistoryDepth[Slot]);
			Mid->SetTextureParameterValue(FName("CameraTexture"), HistoryColor[Slot]);
			Mesh->SetMaterial(0, Mid);
		}
		else
		{
			HistoryGrid[Slot] = 0;
		}
	}

	// Draw the earlier frames, older ones fainter; the newest slot is the live frame, drawn already.
	const bool bShown = bProjectionEnabled && bEnablePGM;
	for (int32 Slot = 0; Slot < Slots; ++Slot)
	{
		UProceduralMeshComponent* Mesh = HistoryMeshes[Slot];
		if (!Mesh)
		{
			continue;
		}
		const int32 Age = (HistoryHead - Slot + Slots) % Slots;
		const bool bDraw = bShown && Age > 0 && HistoryGrid[Slot] == GridVersion && HistoryInstances[Slot];
		Mesh->SetVisibility(bDraw);
		if (bDraw)
		{
			const float Opacity = FMath::Clamp(PointCloud.SplatHistoryOpacity, 0.0f, 1.0f) * static_cast<float>(Frames - Age + 1) / static_cast<float>(Frames);
			HistoryInstances[Slot]->SetScalarParameterValue(FName("SplatOpacity"), Opacity);
		}
	}
}

float URammsCameraProjectorComponent::GetDepthUnnormalize() const
{
	return DetectedDepthFormat == ERammsDepthFormat::Uint16MM || DepthPixelFormat == PF_G16 ? 65535.0f : 1.0f;
}

UTexture* URammsCameraProjectorComponent::FillDepthGaps(UTexture* Source)
{
	const int32 Hold = FMath::Max(0, PointCloud.DepthHoldFrames);
	const int32 Radius = FMath::Clamp(PointCloud.DepthFillRadius, 0, 3);
	UWorld* World = GetWorld();
	if (!IsPointCloud() || !DepthFillMaterial || !World || (Hold == 0 && Radius == 0) || CVarRammsDepthFill.GetValueOnGameThread() == 0
		|| DepthFrameWidth <= 0 || DepthFrameHeight <= 0)
	{
		return Source;
	}
	for (TObjectPtr<UTextureRenderTarget2D>& Target : DepthFillTargets)
	{
		if (!Target || Target->SizeX != DepthFrameWidth || Target->SizeY != DepthFrameHeight)
		{
			// Red: the depth in the source's own units; green: frames since it was measured.
			Target = NewObject<UTextureRenderTarget2D>(this);
			Target->RenderTargetFormat = RTF_RG32f;
			Target->ClearColor = FLinearColor::Black;
			Target->Filter = TF_Nearest;
			Target->bAutoGenerateMips = false;
			Target->InitAutoFormat(DepthFrameWidth, DepthFrameHeight);
			Target->UpdateResourceImmediate(true);
			UE_LOG(LogRammsPGM, Log, TEXT("Depth gap fill on: %dx%d, hold %d frames, fill radius %d"),
				DepthFrameWidth, DepthFrameHeight, Hold, Radius);
		}
	}
	if (!DepthFillInstance)
	{
		DepthFillInstance = UMaterialInstanceDynamic::Create(DepthFillMaterial, this);
	}
	UTextureRenderTarget2D* Previous = DepthFillTargets[DepthFillIndex];
	DepthFillIndex = 1 - DepthFillIndex;
	UTextureRenderTarget2D* Next = DepthFillTargets[DepthFillIndex];
	DepthFillInstance->SetTextureParameterValue(FName("NewDepth"), Source);
	DepthFillInstance->SetTextureParameterValue(FName("PrevDepth"), Previous);
	DepthFillInstance->SetVectorParameterValue(FName("DepthFill"),
		FLinearColor(GetDepthUnnormalize() * DepthScaleToCM, static_cast<float>(Hold), static_cast<float>(Radius), 0.0f));
	DepthFillInstance->SetVectorParameterValue(FName("DepthFillSize"),
		FLinearColor(static_cast<float>(DepthFrameWidth), static_cast<float>(DepthFrameHeight), 0.0f, 0.0f));
	UKismetRenderingLibrary::DrawMaterialToRenderTarget(World, Next, DepthFillInstance);
	return Next;
}

void URammsCameraProjectorComponent::SetDepthTextureWithData(
	UTexture* Texture, int64 Timestamp,
	TConstArrayView<uint8> RawData, EPixelFormat Format, int32 Width, int32 Height)
{
	if (!Texture)
		return;

	CurrentDepthTexture = Texture;
	LastDepthTimestamp = Timestamp;
	DepthRawData.SetNumUninitialized(RawData.Num());
	FMemory::Memcpy(DepthRawData.GetData(), RawData.GetData(), RawData.Num());
	DepthPixelFormat = Format;
	DepthFrameWidth = Width;
	DepthFrameHeight = Height;

	MaybeUpdatePGM();
}

float URammsCameraProjectorComponent::GetLensLimit() const
{
	const auto D = [this](int32 Index) { return static_cast<double>(Distortion.IsValidIndex(Index) ? Distortion[Index] : 0.0f); };
	if (CameraModel == ERammsCameraModel::Equidistant)
	{
		// The first theta where d(theta_d)/d(theta) stops being positive.
		const double K1 = D(0), K2 = D(1), K3 = D(2), K4 = D(3);
		constexpr double Step = 0.0005;
		for (double Theta = Step; Theta < UE_DOUBLE_PI; Theta += Step)
		{
			const double T2 = Theta * Theta;
			if (1.0 + T2 * (3.0 * K1 + T2 * (5.0 * K2 + T2 * (7.0 * K3 + T2 * 9.0 * K4))) <= 0.0)
			{
				return static_cast<float>(Theta - Step);
			}
		}
		return static_cast<float>(UE_DOUBLE_PI);
	}
	if (CameraModel == ERammsCameraModel::BrownConrady)
	{
		// The first r where r * radial(r) stops growing, or the denominator nears zero; checked out
		// to r = 20 (a field of view of 174 degrees), which no pinhole-model lens reaches.
		const double K1 = D(0), K2 = D(1), K3 = D(4), K4 = D(5), K5 = D(6), K6 = D(7);
		const auto	 Distorted = [&](double R, bool& bPole) {
			  const double R2 = R * R;
			  const double Den = 1.0 + R2 * (K4 + R2 * (K5 + R2 * K6));
			  bPole = Den <= 1e-3;
			  return R * (1.0 + R2 * (K1 + R2 * (K2 + R2 * K3))) / Den;
		};
		constexpr double Step = 0.001;
		bool			 bPole = false;
		double			 Previous = 0.0;
		for (double R = Step; R <= 20.0; R += Step)
		{
			const double Now = Distorted(R, bPole);
			if (bPole || Now <= Previous)
			{
				const double Limit = R - Step;
				return static_cast<float>(Limit * Limit);
			}
			Previous = Now;
		}
		return 400.0f;
	}
	return 0.0f;
}

bool URammsCameraProjectorComponent::RefreshCalibration(const FRammsCameraStreamInfo& StreamInfo)
{
	if (bCalibrationApplied && StreamInfo.Intrinsics == AppliedIntrinsics && StreamInfo.CameraModel == AppliedCameraModel
		&& StreamInfo.Distortion == AppliedDistortion && FIntPoint(StreamInfo.Width, StreamInfo.Height) == AppliedSize)
	{
		return false;
	}
	UE_LOG(LogRammsPGM, Log, TEXT("Projector for '%s': calibration changed (%dx%d, lens %d), applied"),
		*StreamInfo.StreamID, StreamInfo.Width, StreamInfo.Height, static_cast<int32>(StreamInfo.CameraModel));
	SetIntrinsicsFromStreamInfo(StreamInfo);
	return true;
}

void URammsCameraProjectorComponent::SetIntrinsicsFromStreamInfo(const FRammsCameraStreamInfo& StreamInfo)
{
	AppliedIntrinsics = StreamInfo.Intrinsics;
	AppliedCameraModel = StreamInfo.CameraModel;
	AppliedDistortion = StreamInfo.Distortion;
	AppliedSize = FIntPoint(StreamInfo.Width, StreamInfo.Height);
	bCalibrationApplied = true;

	ImageWidth = StreamInfo.Width;
	ImageHeight = StreamInfo.Height;

	bColorHasIntrinsics = StreamInfo.Intrinsics.Num() >= 4;
	// The lens goes with the colour stream's own intrinsics; borrowed depth intrinsics are a pinhole's.
	CameraModel = bColorHasIntrinsics ? StreamInfo.CameraModel : ERammsCameraModel::Pinhole;
	Distortion = bColorHasIntrinsics ? StreamInfo.Distortion : TArray<float>();
	if (bColorHasIntrinsics)
	{
		FocalLengthX = StreamInfo.Intrinsics[0];
		FocalLengthY = StreamInfo.Intrinsics[1];
		PrincipalPointX = StreamInfo.Intrinsics[2];
		PrincipalPointY = StreamInfo.Intrinsics[3];
	}
	else
	{
		// Fallback: ~90 deg horizontal FOV, centred, square pixels (one focal length for both axes:
		// fx = W/2 and fy = H/2 would stretch the view vertically by W/H). Replaced by the depth
		// stream's intrinsics when it has them (ApplyCalibrationFromDepth).
		PrincipalPointX = (float)ImageWidth * 0.5f - 0.5f;
		PrincipalPointY = (float)ImageHeight * 0.5f - 0.5f;
		FocalLengthX = (float)ImageWidth * 0.5f;
		FocalLengthY = FocalLengthX;
	}

	// Apply extrinsic if provided
	bColorHasExtrinsic = StreamInfo.bHasExtrinsic;
	if (StreamInfo.bHasExtrinsic)
	{
		SetCameraTransform(StreamInfo.Extrinsic);
	}

	// Auto-configure depth scale from detected format
	if (StreamInfo.DepthFormat != ERammsDepthFormat::Unknown)
	{
		DetectedDepthFormat = StreamInfo.DepthFormat;
		switch (StreamInfo.DepthFormat)
		{
			case ERammsDepthFormat::Uint16MM:
				DepthScaleToCM = 0.1f; // mm → cm
				break;
			case ERammsDepthFormat::Float32CM:
				DepthScaleToCM = 1.0f; // already cm
				break;
			default:
				break;
		}
	}

	ApplyCalibrationFromDepth();
	UpdateDecalSize();
	UpdateMaterialParameters();
}

void URammsCameraProjectorComponent::ApplyDepthStreamFormat(const FRammsCameraStreamInfo& DepthStreamInfo)
{
	// The depth stream's own calibration, for when the colour stream has none.
	if (DepthStreamInfo.Intrinsics.Num() >= 4 && DepthStreamInfo.Width > 0 && DepthStreamInfo.Height > 0)
	{
		DepthStreamIntrinsics = DepthStreamInfo.Intrinsics;
		DepthStreamInfoWidth = DepthStreamInfo.Width;
		DepthStreamInfoHeight = DepthStreamInfo.Height;
	}
	if (DepthStreamInfo.bHasExtrinsic)
	{
		bDepthHasExtrinsic = true;
		DepthStreamExtrinsic = DepthStreamInfo.Extrinsic;
	}

	if (DepthStreamInfo.DepthFormat != ERammsDepthFormat::Unknown)
	{
		DetectedDepthFormat = DepthStreamInfo.DepthFormat;
		switch (DepthStreamInfo.DepthFormat)
		{
			case ERammsDepthFormat::Uint16MM:
				DepthScaleToCM = 0.1f; // mm → cm
				break;
			case ERammsDepthFormat::Float32CM:
				DepthScaleToCM = 1.0f; // already cm
				break;
			default:
				break;
		}
	}

	ApplyCalibrationFromDepth();
	RefreshMaterialParameters();
}

void URammsCameraProjectorComponent::ApplyCalibrationFromDepth()
{
	if (!bColorHasIntrinsics && DepthStreamIntrinsics.Num() >= 4 && DepthStreamInfoWidth > 0 && DepthStreamInfoHeight > 0)
	{
		// FocalLength* and PrincipalPoint* are in colour-image pixels; the depth stream's are in its
		// own. The same view (depth aligned to colour), so scale by the sizes, pixel centres kept.
		if (ImageWidth <= 0 || ImageHeight <= 0)
		{
			ImageWidth = DepthStreamInfoWidth;
			ImageHeight = DepthStreamInfoHeight;
		}
		const float SX = static_cast<float>(ImageWidth) / static_cast<float>(DepthStreamInfoWidth);
		const float SY = static_cast<float>(ImageHeight) / static_cast<float>(DepthStreamInfoHeight);
		FocalLengthX = DepthStreamIntrinsics[0] * SX;
		FocalLengthY = DepthStreamIntrinsics[1] * SY;
		PrincipalPointX = (DepthStreamIntrinsics[2] + 0.5f) * SX - 0.5f;
		PrincipalPointY = (DepthStreamIntrinsics[3] + 0.5f) * SY - 0.5f;
		UE_LOG(LogRammsPGM, Log, TEXT("Projector '%s': no intrinsics on the colour stream; using the depth stream's (fx=%.1f fy=%.1f cx=%.1f cy=%.1f)"),
			*GetName(), FocalLengthX, FocalLengthY, PrincipalPointX, PrincipalPointY);
	}
	if (!bColorHasExtrinsic && bDepthHasExtrinsic)
	{
		SetCameraTransform(DepthStreamExtrinsic);
	}
}

void URammsCameraProjectorComponent::SetColorStreamPose(const FTransform& WorldTransform)
{
	bColorHasExtrinsic = true;
	SetCameraTransform(WorldTransform);
}

void URammsCameraProjectorComponent::SetDepthStreamPose(const FTransform& WorldTransform)
{
	bDepthHasExtrinsic = true;
	DepthStreamExtrinsic = WorldTransform;
	if (!bColorHasExtrinsic)
	{
		SetCameraTransform(WorldTransform);
	}
}

void URammsCameraProjectorComponent::SetDepthViewLighting(bool bEnable)
{
	bDepthViewLighting = bEnable;
	ApplyDepthViewFlags();
}

void URammsCameraProjectorComponent::ApplyDepthViewFlags()
{
	if (!ProcMeshComponent)
	{
		return;
	}
	UProceduralMeshComponent* Mesh = ProcMeshComponent;
	// Scene captures (the simulated robot cameras) are not made to see the depth view: it is the
	// robot's own camera image put back into the scene.
	Mesh->SetHiddenInSceneCapture(true);
	// Unlit: the lighting it can take part in is others' -- its shadow, its place in reflections,
	// ray tracing and indirect lighting. Each is another pass through its vertex shader.
	Mesh->SetCastShadow(bDepthViewLighting);
	Mesh->bVisibleInRayTracing = bDepthViewLighting;
	Mesh->bVisibleInReflectionCaptures = bDepthViewLighting;
	Mesh->bVisibleInRealTimeSkyCaptures = bDepthViewLighting;
	Mesh->bAffectDynamicIndirectLighting = bDepthViewLighting;
	Mesh->bAffectDistanceFieldLighting = bDepthViewLighting;
	Mesh->MarkRenderStateDirty();
}

void URammsCameraProjectorComponent::SetCameraTransform(const FTransform& WorldTransform)
{
	// Use only location and rotation from the extrinsic — ignore scale so that
	// a scaled camera actor (e.g. 0.1 for a small preview mesh) doesn't shrink
	// the projected geometry.
	FTransform Unscaled(WorldTransform.GetRotation(), WorldTransform.GetLocation(), FVector::OneVector);
	SetWorldTransform(Unscaled);
	UpdateCameraTransformParameters();
}

void URammsCameraProjectorComponent::SetProjectionEnabled(bool bEnabled)
{
	bProjectionEnabled = bEnabled;
	if (!bEnabled)
	{
		HideSplatHistory();
	}

	if (DecalComponent)
	{
		DecalComponent->SetVisibility(bProjectionEnabled && !bEnablePGM);
	}

	if (ProcMeshComponent)
	{
		ProcMeshComponent->SetVisibility(bProjectionEnabled && bEnablePGM);
	}
}

void URammsCameraProjectorComponent::SetPGMEnabled(bool bEnabled)
{
	bEnablePGM = bEnabled;
	if (!bEnabled)
	{
		HideSplatHistory();
	}

	if (DecalComponent)
	{
		DecalComponent->SetVisibility(bProjectionEnabled && !bEnablePGM);
	}

	if (ProcMeshComponent)
	{
		ProcMeshComponent->SetVisibility(bProjectionEnabled && bEnablePGM);
		if (!bEnabled)
		{
			ProcMeshComponent->ClearAllMeshSections();
			// Reset grid state so BuildPGMGrid runs on next enable
			LastGridDecimation = -1;
			LastGridDepthW = 0;
			LastGridDepthH = 0;
		}
	}

	// Rebuild mesh immediately if enabling and data is already available
	if (bEnabled)
	{
		MaybeUpdatePGM();
	}
}

void URammsCameraProjectorComponent::SetDepthRenderStyle(ERammsDepthRenderStyle Style)
{
	if (Style == DepthRenderStyle)
	{
		return;
	}
	DepthRenderStyle = Style;
	if (ProcMeshComponent)
	{
		// The other style's mesh and material must not show for a frame under the new one.
		ProcMeshComponent->ClearAllMeshSections();
		LastGridDecimation = -1;
		LastGridDepthW = 0;
		LastGridDepthH = 0;
	}
	LastPGMTimestamp = 0;
	MaybeUpdatePGM();
}

void URammsCameraProjectorComponent::SetPointCloudStyle(const FRammsPointCloudStyle& Style)
{
	PointCloud = Style;
	PointCloud.Decimation = FMath::Max(1, PointCloud.Decimation);
	LastPGMTimestamp = 0;
	MaybeUpdatePGM();
}

void URammsCameraProjectorComponent::SetPGMCustomDepthStencil(bool bEnable, int32 StencilValue)
{
	bPGMRenderCustomDepth = bEnable;
	PGMCustomStencilValue = FMath::Clamp(StencilValue, 0, 255);

	if (ProcMeshComponent)
	{
		ProcMeshComponent->SetRenderCustomDepth(bEnable);
		ProcMeshComponent->SetCustomDepthStencilValue(PGMCustomStencilValue);
	}
}

void URammsCameraProjectorComponent::RefreshMaterialParameters()
{
	UpdateDecalSize();
	UpdateMaterialParameters();
	// Invalidate timestamp so MaybeUpdatePGM forces a rebuild even if no new
	// frames arrived (caller changed Decimation, DepthScale, etc.)
	LastPGMTimestamp = 0;
	MaybeUpdatePGM();
}
