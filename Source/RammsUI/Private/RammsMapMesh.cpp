// Copyright Epic Games, Inc. All Rights Reserved.

// RammsMapMesh.cpp -- see the header.

#include "RammsMapMesh.h"

#include "Async/Async.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RammsSettingsSubsystem.h"
#include "RammsStreamProtocol.h"
#include "RammsStreamingSubsystem.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsMap, Log, All);

using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FIndex3i;

ARammsMapMesh::ARammsMapMesh()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	MapRoot = CreateDefaultSubobject<USceneComponent>(TEXT("MapFrame"));
	MapRoot->SetupAttachment(Root);

	// In /RammsUI/Materials, which the game always cooks.
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultLook(TEXT("/RammsUI/Materials/M_PGM_VertexColor.M_PGM_VertexColor"));
	DefaultMaterial = DefaultLook.Object;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> StyleLook(TEXT("/RammsUI/Materials/M_MapStyle.M_MapStyle"));
	StyleMaterial = StyleLook.Object;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> SeeThroughLook(TEXT("/RammsUI/Materials/M_MapStyleTranslucent.M_MapStyleTranslucent"));
	TranslucentStyleMaterial = SeeThroughLook.Object;
}

// -- Conversion ---------------------------------------------------------------------------------

ARammsMapMesh::FBlock ARammsMapMesh::ConvertBlock(const FRammsMeshBlock& Block)
{
	FBlock Out;
	Out.Index = Block.Index;
	const int32 N = Block.Positions.Num();
	Out.Positions.SetNumUninitialized(N);
	Out.Normals.SetNumUninitialized(N);
	Out.Colors.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		// ROS (metres, y left) to Unreal (cm, y right).
		const FVector3f& P = Block.Positions[i];
		Out.Positions[i] = FVector3f(P.X, -P.Y, P.Z) * 100.0f;
		const FVector3f& Nrm = Block.Normals.IsValidIndex(i) ? Block.Normals[i] : FVector3f::UpVector;
		Out.Normals[i] = FVector3f(Nrm.X, -Nrm.Y, Nrm.Z);
		// The mapper's colours are sRGB bytes; vertex colour is linear.
		const FLinearColor C(Block.Colors.IsValidIndex(i) ? Block.Colors[i] : FColor::White);
		Out.Colors[i] = FVector4f(C.R, C.G, C.B, 1.0f);
	}
	// The triangles as they are. The mapper's front is where (B - A) x (C - A) points (right-handed, and
	// nvblox's normals agree on 98% of a real map's triangles). Flipping y mirrors that to where
	// (C - A) x (B - A) points, which is Unreal's front (VectorUtil::Normal; a UProceduralMeshComponent
	// box's faces): the mirror alone keeps the front the front. Reversing the winding as well turned
	// every triangle away from where the camera saw it, so a single-sided map showed only the backs.
	Out.Triangles.SetNumUninitialized(Block.Triangles.Num() / 3 * 3);
	for (int32 t = 0; t < Out.Triangles.Num(); ++t)
	{
		Out.Triangles[t] = Block.Triangles[t];
	}
	return Out;
}

FIntVector ARammsMapMesh::ChunkOf(const FIntVector& BlockIndex, double BlockSizeMetres, double ChunkSizeCm)
{
	// The block's centre, in the map's own (ROS) axes: the grouping only has to be consistent.
	const FVector3d Centre = (FVector3d(BlockIndex) + FVector3d(0.5)) * BlockSizeMetres * 100.0;
	const double	Size = FMath::Max(ChunkSizeCm, 1.0);
	return FIntVector(FMath::FloorToInt32(Centre.X / Size), FMath::FloorToInt32(Centre.Y / Size), FMath::FloorToInt32(Centre.Z / Size));
}

FTransform ARammsMapMesh::PoseToUnreal(const FVector3d& Position, const FQuat4d& Orientation)
{
	// Mirroring y turns a rotation about axis (x, y, z) into one about (-x, y, -z) by the same angle.
	FQuat Rotation(-Orientation.X, Orientation.Y, -Orientation.Z, Orientation.W);
	Rotation.Normalize();
	return FTransform(Rotation, FVector(Position.X, -Position.Y, Position.Z) * 100.0);
}

void ARammsMapMesh::BuildChunk(const TArray<TSharedPtr<const FBlock>>& Blocks, FDynamicMesh3& Mesh)
{
	Mesh = FDynamicMesh3();
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	Mesh.Attributes()->SetNumUVLayers(1);
	UE::Geometry::FDynamicMeshColorOverlay*	 Colors = Mesh.Attributes()->PrimaryColors();
	UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
	// Each triangle's corners' barycentric coordinates, (1,0), (0,1) and (0,0): M_MapStyle draws the
	// triangles' edges from them (Scan). Three of its own a triangle, so no corner is shared.
	UE::Geometry::FDynamicMeshUVOverlay* Corners = Mesh.Attributes()->GetUVLayer(0);

	TArray<int32> Vid, Eid;
	for (const TSharedPtr<const FBlock>& Block : Blocks)
	{
		if (!Block.IsValid() || Block->IsRemoval())
		{
			continue;
		}
		const int32 N = Block->Positions.Num();
		Vid.SetNumUninitialized(N, EAllowShrinking::No);
		Eid.SetNumUninitialized(N, EAllowShrinking::No);
		for (int32 i = 0; i < N; ++i)
		{
			Vid[i] = Mesh.AppendVertex(FVector3d(Block->Positions[i]));
			// One colour and one normal per vertex, appended together, so they share an element id.
			Eid[i] = Colors->AppendElement(Block->Colors[i]);
			Normals->AppendElement(Block->Normals[i]);
		}
		auto AddTriangle = [&](int32 A, int32 B, int32 C, const FIndex3i& Elements) {
			const int32 T = Mesh.AppendTriangle(A, B, C);
			if (T >= 0)
			{
				Colors->SetTriangle(T, Elements);
				Normals->SetTriangle(T, Elements);
				Corners->SetTriangle(T, FIndex3i(Corners->AppendElement(FVector2f(1.0f, 0.0f)),
											Corners->AppendElement(FVector2f(0.0f, 1.0f)), Corners->AppendElement(FVector2f(0.0f, 0.0f))));
			}
			return T;
		};
		for (int32 t = 0; t + 2 < Block->Triangles.Num(); t += 3)
		{
			const int32 a = Block->Triangles[t], b = Block->Triangles[t + 1], c = Block->Triangles[t + 2];
			if (a == b || b == c || a == c)
			{
				continue; // degenerate
			}
			const FIndex3i Elements(Eid[a], Eid[b], Eid[c]);
			if (AddTriangle(Vid[a], Vid[b], Vid[c], Elements) == FDynamicMesh3::NonManifoldID)
			{
				// An edge already shared by two triangles (marching cubes makes a few): give this one its
				// own corners rather than leave a hole.
				// Its own overlay elements too: an element belongs to one vertex.
				const int32 A = Mesh.AppendVertex(Mesh.GetVertex(Vid[a]));
				const int32 B = Mesh.AppendVertex(Mesh.GetVertex(Vid[b]));
				const int32 C = Mesh.AppendVertex(Mesh.GetVertex(Vid[c]));
				FIndex3i	Own;
				for (int32 k = 0; k < 3; ++k)
				{
					Own[k] = Colors->AppendElement(Block->Colors[k == 0 ? a : k == 1 ? b : c]);
					Normals->AppendElement(Block->Normals[k == 0 ? a : k == 1 ? b : c]);
				}
				AddTriangle(A, B, C, Own);
			}
		}
	}
}

// -- Life ---------------------------------------------------------------------------------------

void ARammsMapMesh::BeginPlay()
{
	Super::BeginPlay();
	// The operator's choices from Settings > 3D view: whether the map shows, and both sides or one.
	if (const URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->ApplyTo(this);
	}
	UGameInstance*			  GameInstance = GetGameInstance();
	URammsStreamingSubsystem* Streaming = GameInstance ? GameInstance->GetSubsystem<URammsStreamingSubsystem>() : nullptr;
	if (!Streaming)
	{
		SetStatus(TEXT("no RammsStreaming subsystem: no map can arrive"));
		return;
	}
	MessageHandle = Streaming->OnNativeMessageReceived.AddUObject(this, &ARammsMapMesh::HandleMessage);
	UE_LOG(LogRammsMap, Log, TEXT("%s: map layer '%s' on channel %d"), *GetName(), *Layer, Channel);
}

void ARammsMapMesh::SetTwoSided(bool bEnable)
{
	bTwoSided = bEnable;
	for (const TPair<FIntVector, TObjectPtr<UDynamicMeshComponent>>& Pair : ChunkComponents)
	{
		if (Pair.Value)
		{
			Pair.Value->SetTwoSided(bEnable); // remakes its render state only when it changes
		}
	}
}

void ARammsMapMesh::SetMapStyle(ERammsMapStyle NewStyle, float NewColourAmount, float NewFlatHue, float NewFlatOpacity, bool bDark)
{
	Style = NewStyle;
	ColourAmount = FMath::Clamp(NewColourAmount, 0.0f, 1.0f);
	FlatHue = NewFlatHue;
	FlatOpacity = FMath::Clamp(NewFlatOpacity, 0.1f, 1.0f);
	bDarkBackground = bDark;
	ApplyStyle();
}

FLinearColor ARammsMapMesh::GetFlatColour(float Hue, bool bDark) const
{
	if (Hue < 0.0f)
	{
		return bDark ? FlatColourDark : FlatColour;
	}
	// HSVToLinearRGB takes the hue in R (degrees), saturation in G and value in B.
	return FLinearColor(FMath::Fmod(Hue, 360.0f), FlatHueSaturation, bDark ? FlatHueValueDark : FlatHueValue).HSVToLinearRGB();
}

bool ARammsMapMesh::IsSeeThrough() const
{
	return Style == ERammsMapStyle::Flat && FlatOpacity < 0.999f && TranslucentInstance;
}

UMaterialInterface* ARammsMapMesh::GetLookMaterial() const
{
	if (IsSeeThrough())
	{
		return TranslucentInstance;
	}
	if (Style != ERammsMapStyle::Colour && StyleInstance)
	{
		return StyleInstance;
	}
	UMaterialInterface* Look = Material ? Material.Get() : DefaultMaterial.Get();
	return Look ? Look : (GEngine ? GEngine->VertexColorMaterial.Get() : nullptr);
}

void ARammsMapMesh::ApplyStyle()
{
	if (Style != ERammsMapStyle::Colour && StyleMaterial)
	{
		if (!StyleInstance || StyleInstance->Parent != StyleMaterial)
		{
			StyleInstance = UMaterialInstanceDynamic::Create(StyleMaterial, this);
		}
		if (TranslucentStyleMaterial && (!TranslucentInstance || TranslucentInstance->Parent != TranslucentStyleMaterial))
		{
			TranslucentInstance = UMaterialInstanceDynamic::Create(TranslucentStyleMaterial, this);
		}
		// Everything off, then what this style turns on: Muted and Flat are the mapper's colours
		// changed; Scan replaces them.
		float		 Saturation = 1.0f, Flat = 0.0f, Fill = 0.0f, Shade = 0.0f, Lines = 0.0f, Contours = 0.0f, Sweep = 0.0f;
		FLinearColor FlatTo = GetFlatColour(FlatHue, bDarkBackground);
		switch (Style)
		{
			case ERammsMapStyle::Muted:
				// Less colour, and faded a little towards a quiet grey (Flat's blend, with that grey).
				Saturation = ColourAmount;
				Flat = MutedFade;
				FlatTo = bDarkBackground ? MutedFadeColourDark : MutedFadeColour;
				Shade = 0.35f;
				break;
			case ERammsMapStyle::Flat:
				Flat = 1.0f;
				Shade = 1.0f;
				break;
			case ERammsMapStyle::Scan:
				Fill = 1.0f;
				Shade = 0.8f;
				Lines = ScanLinesBrightness;
				Contours = 1.0f;
				Sweep = 1.0f;
				break;
			default:
				break;
		}
		for (UMaterialInstanceDynamic* M : { StyleInstance.Get(), TranslucentInstance.Get() })
		{
			if (!M)
			{
				continue;
			}
			M->SetScalarParameterValue(TEXT("Saturation"), Saturation);
			M->SetScalarParameterValue(TEXT("FlatAmount"), Flat);
			M->SetVectorParameterValue(TEXT("FlatColor"), FlatTo);
			M->SetScalarParameterValue(TEXT("FillAmount"), Fill);
			M->SetVectorParameterValue(TEXT("FillColor"), ScanFillColour);
			M->SetScalarParameterValue(TEXT("ShadeAmount"), Shade);
			M->SetScalarParameterValue(TEXT("WireAmount"), Lines);
			M->SetVectorParameterValue(TEXT("WireColor"), ScanLineColour);
			M->SetScalarParameterValue(TEXT("WireFadeStart"), ScanLinesFadeStart);
			M->SetScalarParameterValue(TEXT("WireFadeLength"), ScanLinesFadeLength);
			M->SetScalarParameterValue(TEXT("ContourAmount"), ScanContourSpacing > 0.0f ? Contours : 0.0f);
			M->SetScalarParameterValue(TEXT("ContourSpacing"), FMath::Max(ScanContourSpacing, 1.0f));
			M->SetScalarParameterValue(TEXT("ScanAmount"), Sweep);
			M->SetScalarParameterValue(TEXT("ScanSpeed"), ScanSweepSpeed);
			M->SetScalarParameterValue(TEXT("ScanPeriod"), ScanSweepPeriod);
		}
		if (TranslucentInstance)
		{
			TranslucentInstance->SetScalarParameterValue(TEXT("Opacity"), FlatOpacity);
		}
	}
	UMaterialInterface* Look = GetLookMaterial();
	for (const TPair<FIntVector, TObjectPtr<UDynamicMeshComponent>>& Pair : ChunkComponents)
	{
		if (Pair.Value)
		{
			Pair.Value->SetMaterial(0, Look); // no change, no work
		}
	}
}

void ARammsMapMesh::SetShowMap(bool bShow)
{
	bShowMap = bShow;
	for (const TPair<FIntVector, TObjectPtr<UDynamicMeshComponent>>& Pair : ChunkComponents)
	{
		if (Pair.Value)
		{
			Pair.Value->SetVisibility(bShow);
		}
	}
}

void ARammsMapMesh::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UGameInstance* GameInstance = GetGameInstance();
	if (URammsStreamingSubsystem* Streaming = GameInstance ? GameInstance->GetSubsystem<URammsStreamingSubsystem>() : nullptr)
	{
		Streaming->OnNativeMessageReceived.Remove(MessageHandle);
	}
	MessageHandle.Reset();
	// The workers hold copies only, never this actor: their results are dropped.
	Pending.Reset();
	Builds.Reset();
	Super::EndPlay(EndPlayReason);
}

void ARammsMapMesh::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Apply decoded updates in the order they came, stopping at the first still being decoded.
	int32 Done = 0;
	while (Done < Pending.Num() && Pending[Done].IsReady())
	{
		if (TSharedPtr<FUpdate> Update = Pending[Done].Get())
		{
			if (Update->Pose.IsSet())
			{
				ApplyPose(Update->Pose.GetValue());
			}
			else
			{
				ApplyUpdate(*Update);
			}
		}
		++Done;
	}
	if (Done > 0)
	{
		Pending.RemoveAt(0, Done);
	}

	// Following the pose turned off: the map's frame is the robot's again.
	if (!bFollowPose && MapRoot && !MapRoot->GetRelativeTransform().Equals(FTransform::Identity))
	{
		MapRoot->SetRelativeTransform(FTransform::Identity);
	}

	FinishBuilds();
	StartBuilds();
}

// -- Messages -----------------------------------------------------------------------------------

void ARammsMapMesh::HandleMessage(int32 ConnectionId, const FRammsStreamMessage& Message)
{
	if (Message.Header.ChannelID != Channel)
	{
		return;
	}
	if (Message.Header.MessageType == ERammsStreamMessageType::MetadataOnly)
	{
		FRammsMapPose Pose;
		if (RammsMeshBlocks::ParsePose(Message, Pose) && (Layer.IsEmpty() || Pose.Layer == Layer))
		{
			if (Pending.IsEmpty())
			{
				ApplyPose(Pose);
			}
			else
			{
				// Behind the map updates still decoding: applied after them, against their frame.
				TSharedPtr<FUpdate> Update = MakeShared<FUpdate>();
				Update->Pose = Pose;
				Pending.Add(MakeFulfilledPromise<TSharedPtr<FUpdate>>(Update).GetFuture());
			}
		}
		return;
	}
	if (Message.Header.MessageType != ERammsStreamMessageType::MeshBlocks)
	{
		return;
	}
	// Decode and convert on a worker, from a copy: the message is only lent for this call.
	TSharedRef<FRammsStreamMessage> Copy = MakeShared<FRammsStreamMessage>(Message);
	Pending.Add(Async(EAsyncExecution::ThreadPool, [Copy]() -> TSharedPtr<FUpdate> {
		TSharedPtr<FUpdate>		Update = MakeShared<FUpdate>();
		TArray<FRammsMeshBlock> Decoded;
		if (RammsMeshBlocks::Decode(*Copy, Update->Info, Decoded, Update->Error))
		{
			Update->Blocks.Reserve(Decoded.Num());
			for (const FRammsMeshBlock& Block : Decoded)
			{
				Update->Blocks.Add(MakeShared<const FBlock>(ConvertBlock(Block)));
			}
		}
		return Update;
	}));
}

void ARammsMapMesh::ApplyUpdate(FUpdate& Update)
{
	if (!Update.Error.IsEmpty())
	{
		SetStatus(FString::Printf(TEXT("a map message was refused: %s"), *Update.Error));
		return;
	}
	const FRammsMeshBlocksInfo& Info = Update.Info;
	if (!Layer.IsEmpty() && Info.Layer != Layer)
	{
		return;
	}
	if (bHaveEpoch && Info.Epoch != Epoch)
	{
		ClearMap(TEXT("the mapper restarted (new epoch)"));
	}
	else if (BlockSize > 0.0f && !FMath::IsNearlyEqual(BlockSize, static_cast<float>(Info.BlockSize)))
	{
		ClearMap(TEXT("the block size changed"));
	}
	else if (Info.bClear)
	{
		// Every time, even with no blocks left: a build still running must not bring back what it held.
		ClearMap(TEXT("the sender cleared it"));
	}
	bHaveEpoch = true;
	Epoch = Info.Epoch;
	BlockSize = static_cast<float>(Info.BlockSize);
	VoxelSize = static_cast<float>(Info.VoxelSize);
	if (MapFrame != Info.Frame)
	{
		MapFrame = Info.Frame;
		UE_LOG(LogRammsMap, Log, TEXT("%s: map frame '%s', blocks of %.2f m, voxels of %.3f m, from '%s'"), *GetName(), *MapFrame,
			BlockSize, VoxelSize, *Info.Source);
		if (EarlyPose.IsSet())
		{
			const FRammsMapPose Pose = EarlyPose.GetValue();
			EarlyPose.Reset();
			ApplyPose(Pose);
		}
	}

	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	for (const TSharedPtr<const FBlock>& Block : Update.Blocks)
	{
		const FIntVector ChunkIndex = ChunkOf(Block->Index, Info.BlockSize, ChunkSize);
		FChunk&			 Chunk = Chunks.FindOrAdd(ChunkIndex);
		if (Block->IsRemoval())
		{
			if (Chunk.Blocks.Remove(Block->Index) > 0)
			{
				--BlockCount;
			}
		}
		else
		{
			if (!Chunk.Blocks.Contains(Block->Index))
			{
				++BlockCount;
			}
			Chunk.Blocks.Add(Block->Index, Block);
		}
		if (!Chunk.bDirty)
		{
			Chunk.bDirty = true;
			DirtyChunks.Add(ChunkIndex);
		}
		Chunk.LastChange = Now;
	}
	++MessageCount;
	SetStatus(FString());
}

void ARammsMapMesh::ApplyPose(const FRammsMapPose& Pose)
{
	if (!bFollowPose)
	{
		return;
	}
	if (!RobotFrame.IsEmpty() && !Pose.ChildFrame.IsEmpty() && Pose.ChildFrame != RobotFrame)
	{
		SetStatus(FString::Printf(TEXT("a pose of '%s' was ignored: the robot is '%s'"), *Pose.ChildFrame, *RobotFrame));
		return;
	}
	if (MapFrame.IsEmpty())
	{
		EarlyPose = Pose; // which frame it must be in is not known yet
		return;
	}
	if (!Pose.Frame.IsEmpty() && Pose.Frame != MapFrame)
	{
		SetStatus(FString::Printf(TEXT("a pose in '%s' was ignored: the map is in '%s'"), *Pose.Frame, *MapFrame));
		return;
	}
	// The robot's pose in the map; the world is the robot's, so the map moves by its inverse.
	MapRoot->SetRelativeTransform(PoseToUnreal(Pose.Position, Pose.Orientation).Inverse());
	if (!bHavePose)
	{
		bHavePose = true;
		UE_LOG(LogRammsMap, Log, TEXT("%s: first pose: '%s' at %s in '%s'"), *GetName(), *Pose.ChildFrame, *Pose.Position.ToCompactString(), *Pose.Frame);
	}
}

void ARammsMapMesh::ClearMap(const TCHAR* Why)
{
	if (BlockCount > 0 || Builds.Num() > 0)
	{
		UE_LOG(LogRammsMap, Log, TEXT("%s: map cleared: %s (%d blocks, %d chunks)"), *GetName(), Why, BlockCount, ChunkCount);
	}
	for (const TPair<FIntVector, TObjectPtr<UDynamicMeshComponent>>& Pair : ChunkComponents)
	{
		if (Pair.Value)
		{
			Pair.Value->DestroyComponent();
		}
	}
	ChunkComponents.Reset();
	Chunks.Reset();
	DirtyChunks.Reset();
	++Generation; // builds still running belong to the map just cleared
	BlockCount = 0;
	ChunkCount = 0;
	TriangleCount = 0;
}

// -- Chunks -------------------------------------------------------------------------------------

void ARammsMapMesh::StartBuilds()
{
	// Oldest change first. A chunk left with no blocks goes at once, whatever is building: a build of
	// it still running finds it gone and is dropped. One still building waits its turn, keeping its place.
	TArray<FIntVector> Waiting;
	for (const FIntVector& Key : DirtyChunks)
	{
		FChunk* Chunk = Chunks.Find(Key);
		if (!Chunk)
		{
			continue;
		}
		if (Chunk->Blocks.Num() == 0)
		{
			if (TObjectPtr<UDynamicMeshComponent>* Component = ChunkComponents.Find(Key))
			{
				if (*Component)
				{
					(*Component)->DestroyComponent();
				}
				ChunkComponents.Remove(Key);
			}
			TriangleCount -= Chunk->Triangles;
			Chunks.Remove(Key);
			continue;
		}
		if (Chunk->bBuilding || Builds.Num() >= MaxBuildsInFlight)
		{
			Waiting.Add(Key);
			continue;
		}
		TArray<TSharedPtr<const FBlock>> Blocks;
		Chunk->Blocks.GenerateValueArray(Blocks);
		Chunk->bDirty = false;
		Chunk->bBuilding = true;
		Chunk->BuildSerial = ++LastBuildSerial;
		FBuild& Build = Builds.AddDefaulted_GetRef();
		Build.Chunk = Key;
		Build.Generation = Generation;
		Build.Serial = Chunk->BuildSerial;
		Build.Mesh = Async(EAsyncExecution::ThreadPool, [Blocks = MoveTemp(Blocks)]() -> TSharedPtr<FDynamicMesh3> {
			TSharedPtr<FDynamicMesh3> Mesh = MakeShared<FDynamicMesh3>();
			BuildChunk(Blocks, *Mesh);
			return Mesh;
		});
	}
	DirtyChunks = MoveTemp(Waiting);
	ChunkCount = ChunkComponents.Num();
}

void ARammsMapMesh::FinishBuilds()
{
	for (int32 i = Builds.Num() - 1; i >= 0; --i)
	{
		if (!Builds[i].Mesh.IsReady())
		{
			continue;
		}
		FBuild Build = MoveTemp(Builds[i]);
		Builds.RemoveAt(i);
		FChunk* Chunk = Build.Generation == Generation ? Chunks.Find(Build.Chunk) : nullptr;
		if (!Chunk || !Chunk->bBuilding || Chunk->BuildSerial != Build.Serial)
		{
			continue; // cleared, or emptied (and perhaps made again), while it was built
		}
		Chunk->bBuilding = false;
		TSharedPtr<FDynamicMesh3> Mesh = Build.Mesh.Get();
		if (!Mesh.IsValid())
		{
			continue;
		}
		TObjectPtr<UDynamicMeshComponent>& Component = ChunkComponents.FindOrAdd(Build.Chunk);
		if (!Component)
		{
			Component = MakeChunkComponent(Build.Chunk);
		}
		TriangleCount += Mesh->TriangleCount() - Chunk->Triangles;
		Chunk->Triangles = Mesh->TriangleCount();
		Component->SetMesh(MoveTemp(*Mesh));
	}
	ChunkCount = ChunkComponents.Num();
}

UDynamicMeshComponent* ARammsMapMesh::MakeChunkComponent(const FIntVector& Chunk)
{
	const FName			   Name = *FString::Printf(TEXT("Chunk_%d_%d_%d"), Chunk.X, Chunk.Y, Chunk.Z);
	UDynamicMeshComponent* Component = NewObject<UDynamicMeshComponent>(this, Name);
	Component->SetupAttachment(MapRoot);
	// Taps go through to the world: URammsWorldTapLayer traces the visibility channel.
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCollisionResponseToAllChannels(ECR_Ignore);
	Component->SetGenerateOverlapEvents(false);
	// The camera projection's decal must not paint the camera image over the map.
	Component->SetReceivesDecals(false);
	Component->SetCastShadow(false);
	// Never the component's own vertex colour override: its class-wide material is set only by the
	// editor's modelling tools, and is null in a game (see ARammsDepthSheet::ApplyLook).
	Component->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::None);
	// The material is single-sided (M_PGM_VertexColor), so this alone decides whether backs are drawn.
	Component->SetTwoSided(bTwoSided);
	Component->SetVisibility(bShowMap);
	Component->SetShadowsEnabled(false);
	// Drawn before the other see-through things (zones, boxes) when the map is see-through itself.
	Component->SetTranslucentSortPriority(-1);
	Component->SetMaterial(0, GetLookMaterial());
	Component->RegisterComponent();
	return Component;
}

double ARammsMapMesh::GetChunkLastChange(const FIntVector& Chunk) const
{
	const FChunk* Found = Chunks.Find(Chunk);
	return Found ? Found->LastChange : -1.0;
}

void ARammsMapMesh::SetStatus(const FString& NewStatus)
{
	if (Status != NewStatus && !NewStatus.IsEmpty())
	{
		UE_LOG(LogRammsMap, Warning, TEXT("%s: %s"), *GetName(), *NewStatus);
	}
	Status = NewStatus;
}

bool ARammsMapMesh::GetMapToWorld(FTransform& OutTransform) const
{
	OutTransform = MapRoot ? MapRoot->GetComponentTransform() : GetActorTransform();
	return bHavePose && bFollowPose;
}
