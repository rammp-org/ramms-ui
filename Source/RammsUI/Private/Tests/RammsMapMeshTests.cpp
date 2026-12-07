// Copyright Epic Games, Inc. All Rights Reserved.

// Tests for ARammsMapMesh's conversions: a map's blocks and the robot's pose, from ROS's convention
// to Unreal's, the chunks blocks are drawn in, and a chunk's mesh.

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Misc/AutomationTest.h"
#include "VectorUtil.h"
#include "RammsMapMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	/** A quad on the floor at z = 0.1 m, facing up (counter-clockwise from above, ROS). */
	FRammsMeshBlock FloorQuad(const FIntVector& Index)
	{
		FRammsMeshBlock Block;
		Block.Index = Index;
		Block.Positions = { { 0.05f, 0.05f, 0.1f }, { 0.35f, 0.05f, 0.1f }, { 0.35f, 0.35f, 0.1f }, { 0.05f, 0.35f, 0.1f } };
		Block.Colors = { FColor::Red, FColor::Green, FColor::Blue, FColor::White };
		Block.Normals = { FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector, FVector3f::UpVector };
		Block.Triangles = { 0, 1, 2, 0, 2, 3 };
		return Block;
	}

	/** A wall facing ROS +y (left of a robot at the origin facing +x). */
	FRammsMeshBlock WallFacingLeft()
	{
		FRammsMeshBlock Block;
		Block.Positions = { { 0.0f, 0.2f, 0.0f }, { 0.0f, 0.2f, 0.3f }, { 0.3f, 0.2f, 0.0f } };
		Block.Colors = { FColor(128, 128, 128), FColor(128, 128, 128), FColor(128, 128, 128) };
		Block.Normals = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 1, 0 } };
		Block.Triangles = { 0, 1, 2 }; // (0,0,.3) x (.3,0,0) = (0,.09,0): +y, counter-clockwise seen from +y
		return Block;
	}

	/** Where triangle Tri's front faces in Unreal: the engine's own VectorUtil::Normal, (C - A) x (B - A). */
	FVector3f FaceNormal(const ARammsMapMesh::FBlock& Block, int32 Tri)
	{
		const FVector3d A(Block.Positions[Block.Triangles[Tri * 3]]);
		const FVector3d B(Block.Positions[Block.Triangles[Tri * 3 + 1]]);
		const FVector3d C(Block.Positions[Block.Triangles[Tri * 3 + 2]]);
		return FVector3f(UE::Geometry::VectorUtil::Normal(A, B, C));
	}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsMapMeshConvert, "Ramms.UI.Map.ConvertBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsMapMeshConvert::RunTest(const FString& Parameters)
{
	const ARammsMapMesh::FBlock Quad = ARammsMapMesh::ConvertBlock(FloorQuad(FIntVector(0, 0, 0)));
	TestTrue(TEXT("metres to cm, y flipped"), Quad.Positions[1].Equals(FVector3f(35.0f, -5.0f, 10.0f), 1e-3f));
	TestTrue(TEXT("normal up stays up"), Quad.Normals[0].Equals(FVector3f::UpVector, 1e-6f));
	TestTrue(TEXT("sRGB red to linear"), FMath::IsNearlyEqual(Quad.Colors[0].X, 1.0f) && Quad.Colors[0].Y == 0.0f && Quad.Colors[0].W == 1.0f);
	// The mirror (y flipped) is all the winding needs: the triangles keep the mapper's order.
	TestTrue(TEXT("winding kept"), Quad.Triangles == TArray<uint16>({ 0, 1, 2, 0, 2, 3 }));
	// Unreal's front (VectorUtil::Normal) is the side the mapper's normal points to: a single-sided
	// floor shows from above.
	TestTrue(TEXT("the floor faces up"), FaceNormal(Quad, 0).Equals(FVector3f::UpVector, 1e-4f));
	TestTrue(TEXT("both triangles"), FaceNormal(Quad, 1).Equals(FVector3f::UpVector, 1e-4f));

	const ARammsMapMesh::FBlock Wall = ARammsMapMesh::ConvertBlock(WallFacingLeft());
	// Left of the robot is ROS +y and Unreal -y.
	TestTrue(TEXT("the wall faces left (-y)"), FaceNormal(Wall, 0).Equals(FVector3f(0, -1, 0), 1e-4f));
	TestTrue(TEXT("its normal too"), Wall.Normals[0].Equals(FVector3f(0, -1, 0), 1e-6f));
	TestTrue(TEXT("grey to linear"), FMath::IsNearlyEqual(Wall.Colors[0].X, FLinearColor(FColor(128, 128, 128)).R));

	FRammsMeshBlock Removal;
	Removal.Index = FIntVector(3, -4, 1);
	TestTrue(TEXT("a removal stays one"), ARammsMapMesh::ConvertBlock(Removal).IsRemoval());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsMapMeshChunks, "Ramms.UI.Map.Chunks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsMapMeshChunks::RunTest(const FString& Parameters)
{
	// 0.4 m blocks in 2 m chunks: five blocks a chunk along each axis.
	TestTrue(TEXT("origin"), ARammsMapMesh::ChunkOf(FIntVector(0, 0, 0), 0.4, 200.0) == FIntVector(0, 0, 0));
	TestTrue(TEXT("fifth block"), ARammsMapMesh::ChunkOf(FIntVector(4, 4, 4), 0.4, 200.0) == FIntVector(0, 0, 0));
	TestTrue(TEXT("sixth block"), ARammsMapMesh::ChunkOf(FIntVector(5, 0, 0), 0.4, 200.0) == FIntVector(1, 0, 0));
	TestTrue(TEXT("negative"), ARammsMapMesh::ChunkOf(FIntVector(-1, -5, -6), 0.4, 200.0) == FIntVector(-1, -1, -2));
	// A block size that does not divide the chunk: each block still lands in one chunk, by its centre.
	TestTrue(TEXT("0.32 m blocks"), ARammsMapMesh::ChunkOf(FIntVector(6, 0, 0), 0.32, 200.0) == FIntVector(1, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsMapMeshPose, "Ramms.UI.Map.Pose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsMapMeshPose::RunTest(const FString& Parameters)
{
	// The robot at (1, 2) in the map, turned 90 degrees left (ROS yaw +90): facing the map's +y.
	const double	 S = FMath::Sqrt(0.5);
	const FTransform RobotInMap = ARammsMapMesh::PoseToUnreal(FVector3d(1.0, 2.0, 0.0), FQuat4d(0.0, 0.0, S, S));
	const FTransform MapInRobot = RobotInMap.Inverse(); // what the map actor's MapFrame is set to

	// One metre ahead of it is (1, 3) in the map: Unreal (100, -300). In the robot's frame, 100 cm ahead.
	TestTrue(TEXT("ahead"), MapInRobot.TransformPosition(FVector(100, -300, 0)).Equals(FVector(100, 0, 0), 1e-3));
	// One metre to its left is (0, 2) in the map: Unreal (0, -200). Left of the robot is Unreal -y.
	TestTrue(TEXT("left"), MapInRobot.TransformPosition(FVector(0, -200, 0)).Equals(FVector(0, -100, 0), 1e-3));
	// Its own position is the world's origin.
	TestTrue(TEXT("itself"), MapInRobot.TransformPosition(FVector(100, -200, 0)).Equals(FVector::ZeroVector, 1e-3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRammsMapMeshBuild, "Ramms.UI.Map.BuildChunk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRammsMapMeshBuild::RunTest(const FString& Parameters)
{
	TArray<TSharedPtr<const ARammsMapMesh::FBlock>> Blocks;
	Blocks.Add(MakeShared<const ARammsMapMesh::FBlock>(ARammsMapMesh::ConvertBlock(FloorQuad(FIntVector(0, 0, 0)))));
	Blocks.Add(MakeShared<const ARammsMapMesh::FBlock>(ARammsMapMesh::ConvertBlock(WallFacingLeft())));
	FRammsMeshBlock Removal;
	Blocks.Add(MakeShared<const ARammsMapMesh::FBlock>(ARammsMapMesh::ConvertBlock(Removal)));

	UE::Geometry::FDynamicMesh3 Mesh;
	ARammsMapMesh::BuildChunk(Blocks, Mesh);
	TestEqual(TEXT("vertices"), Mesh.VertexCount(), 7);
	TestEqual(TEXT("triangles"), Mesh.TriangleCount(), 3);
	const UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
	TestTrue(TEXT("every triangle coloured"), Colors && Colors->IsSetTriangle(0) && Colors->IsSetTriangle(2));
	TestTrue(TEXT("the wall's colour"), Colors && FMath::IsNearlyEqual(Colors->GetElement(Colors->GetTriangle(2).A).X, FLinearColor(FColor(128, 128, 128)).R));
	TestTrue(TEXT("every triangle has normals"), Mesh.Attributes()->PrimaryNormals()->IsSetTriangle(2));

	// Two triangles on one edge already make it full; a third is given corners of its own, not dropped.
	TSharedPtr<ARammsMapMesh::FBlock> Fan = MakeShared<ARammsMapMesh::FBlock>();
	Fan->Positions = { { 0, 0, 0 }, { 10, 0, 0 }, { 0, 10, 0 }, { 0, -10, 0 }, { 0, 0, 10 } };
	Fan->Normals.Init(FVector3f::UpVector, 5);
	Fan->Colors.Init(FVector4f(1, 1, 1, 1), 5);
	Fan->Triangles = { 0, 1, 2, 1, 0, 3, 0, 1, 4 };
	{
		UE::Geometry::FDynamicMesh3 FanMesh;
		TArray<TSharedPtr<const ARammsMapMesh::FBlock>> FanBlocks;
		FanBlocks.Add(Fan);
		ARammsMapMesh::BuildChunk(FanBlocks, FanMesh);
		TestEqual(TEXT("a non-manifold edge keeps all its triangles"), FanMesh.TriangleCount(), 3);
		// Each triangle's colour and normal elements belong to its own corners, the extra one's included.
		const UE::Geometry::FDynamicMeshColorOverlay*  FanColors = FanMesh.Attributes()->PrimaryColors();
		const UE::Geometry::FDynamicMeshNormalOverlay* FanNormals = FanMesh.Attributes()->PrimaryNormals();
		for (const int32 Tid : FanMesh.TriangleIndicesItr())
		{
			const UE::Geometry::FIndex3i Corners = FanMesh.GetTriangle(Tid);
			const UE::Geometry::FIndex3i ColorIds = FanColors->GetTriangle(Tid);
			const UE::Geometry::FIndex3i NormalIds = FanNormals->GetTriangle(Tid);
			for (int32 k = 0; k < 3; ++k)
			{
				TestEqual(TEXT("a colour element on its own corner"), FanColors->GetParentVertex(ColorIds[k]), Corners[k]);
				TestEqual(TEXT("a normal element on its own corner"), FanNormals->GetParentVertex(NormalIds[k]), Corners[k]);
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
