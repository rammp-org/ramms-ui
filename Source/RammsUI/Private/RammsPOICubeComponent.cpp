// RammsPOICubeComponent.cpp

#include "RammsPOICubeComponent.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/CollisionProfile.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UDynamicMesh.h"
#include "VectorUtil.h"

#include <algorithm>

DEFINE_LOG_CATEGORY_STATIC(LogRammsPOICube, Log, All);

using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FDynamicMeshMaterialAttribute;
using UE::Geometry::FDynamicMeshNormalOverlay;
using UE::Geometry::FDynamicMeshUVOverlay;
using UE::Geometry::FIndex3i;

namespace RammsPOICube
{
	/** The six faces of a binary-ordered box, each as a ring of four corners. */
	static const int32 Faces[6][4] = {
		{0, 2, 6, 4}, // -X
		{1, 3, 7, 5}, // +X
		{0, 4, 5, 1}, // -Y
		{2, 3, 7, 6}, // +Y
		{0, 1, 3, 2}, // -Z
		{4, 5, 7, 6}, // +Z
	};

	/**
	 * Whether each face's ring must be reversed to wind outward. Taken from a unit cube rather than
	 * hard-coded, using the same normal FDynamicMesh3 renders with, so it is right by construction
	 * whatever the engine's winding convention is. Every box this file draws is right-handed in
	 * binary order, so the unit cube answers for all of them.
	 */
	static const bool* FaceFlips()
	{
		static bool Flips[6];
		static bool bInit = false;
		if (!bInit)
		{
			for (int32 F = 0; F < 6; ++F)
			{
				FVector3d C[4];
				FVector3d FaceCentre = FVector3d::ZeroVector;
				for (int32 K = 0; K < 4; ++K)
				{
					const int32 I = Faces[F][K];
					C[K] = FVector3d(I & 1, (I >> 1) & 1, (I >> 2) & 1);
					FaceCentre += C[K] * 0.25;
				}
				const FVector3d N = UE::Geometry::VectorUtil::Normal(C[0], C[1], C[2]);
				Flips[F] = N.Dot(FaceCentre - FVector3d(0.5, 0.5, 0.5)) < 0.0;
			}
			bInit = true;
		}
		return Flips;
	}

	static double Det(const FVector& A, const FVector& B, const FVector& C)
	{
		return FVector::DotProduct(FVector::CrossProduct(A, B), C);
	}

	/**
	 * Recover binary order from 8 unordered box corners. Corner 0 is the first point; every choice
	 * of three other points as its edges predicts where the remaining four corners must be, and the
	 * choice whose prediction matches the remaining points best wins (35 choices x 24 matchings).
	 * Reconstruction rather than "farthest point is the diagonal" or "nearest three are the edges":
	 * both of those break on long thin boxes once there is any noise, and POIs are often exactly
	 * that (a shelf edge, a handle).
	 */
	static bool OrderAuto(const FVector In[8], FVector Out[8])
	{
		const FVector P0 = In[0];
		double Far = 0.0;
		for (int32 I = 1; I < 8; ++I)
		{
			Far = FMath::Max(Far, FVector::DistSquared(In[I], P0));
		}
		if (Far < UE_KINDA_SMALL_NUMBER)
		{
			return false;
		}

		// All 24 orderings of 4 items, generated once.
		static int32 Perms[24][4];
		static bool bPermsInit = false;
		if (!bPermsInit)
		{
			int32 Idx[4] = {0, 1, 2, 3};
			int32 N = 0;
			do
			{
				FMemory::Memcpy(Perms[N++], Idx, sizeof(Idx));
			} while (std::next_permutation(Idx, Idx + 4));
			bPermsInit = true;
		}

		double Best = TNumericLimits<double>::Max();
		int32 BestEdges[3] = {1, 2, 4};
		int32 BestRest[4] = {3, 5, 6, 7};
		for (int32 A = 1; A < 8; ++A)
		{
			for (int32 B = A + 1; B < 8; ++B)
			{
				for (int32 C = B + 1; C < 8; ++C)
				{
					const FVector EA = In[A] - P0, EB = In[B] - P0, EC = In[C] - P0;
					// Where corners 3, 5, 6, 7 must be if A, B, C are the X, Y, Z edges.
					const FVector Want[4] = {P0 + EA + EB, P0 + EA + EC, P0 + EB + EC, P0 + EA + EB + EC};
					int32 Rest[4];
					int32 N = 0;
					for (int32 I = 1; I < 8; ++I)
					{
						if (I != A && I != B && I != C)
						{
							Rest[N++] = I;
						}
					}
					for (int32 Pi = 0; Pi < 24; ++Pi)
					{
						double Err = 0.0;
						for (int32 K = 0; K < 4 && Err < Best; ++K)
						{
							Err += FVector::DistSquared(In[Rest[Perms[Pi][K]]], Want[K]);
						}
						if (Err < Best)
						{
							Best = Err;
							BestEdges[0] = A;
							BestEdges[1] = B;
							BestEdges[2] = C;
							for (int32 K = 0; K < 4; ++K)
							{
								BestRest[K] = Rest[Perms[Pi][K]];
							}
						}
					}
				}
			}
		}

		Out[0] = P0;
		Out[1] = In[BestEdges[0]];
		Out[2] = In[BestEdges[1]];
		Out[4] = In[BestEdges[2]];
		Out[3] = In[BestRest[0]];
		Out[5] = In[BestRest[1]];
		Out[6] = In[BestRest[2]];
		Out[7] = In[BestRest[3]];
		return true;
	}
} // namespace RammsPOICube

// ── Corner ordering ─────────────────────────────────────────────────────────

bool URammsPOICubeComponent::OrderCubeCorners(const TArray<FVector>& Corners, ERammsCubeCornerOrder Order,
	TArray<FVector>& OutBinaryCorners)
{
	OutBinaryCorners.Reset();
	if (Corners.Num() != 8)
	{
		return false;
	}
	for (const FVector& C : Corners)
	{
		if (C.ContainsNaN())
		{
			return false;
		}
	}

	// Map[i] = which input point is binary corner i.
	static const int32 RingsMap[8] = {0, 1, 3, 2, 4, 5, 7, 6};
	static const int32 BinaryMap[8] = {0, 1, 2, 3, 4, 5, 6, 7};
	static const int32 Open3DMap[8] = {0, 1, 2, 7, 3, 6, 5, 4};

	FVector B[8];
	switch (Order)
	{
	case ERammsCubeCornerOrder::Auto:
		if (!RammsPOICube::OrderAuto(Corners.GetData(), B))
		{
			return false;
		}
		break;
	case ERammsCubeCornerOrder::BottomTopRings:
		for (int32 I = 0; I < 8; ++I) { B[I] = Corners[RingsMap[I]]; }
		break;
	case ERammsCubeCornerOrder::Open3D:
		for (int32 I = 0; I < 8; ++I) { B[I] = Corners[Open3DMap[I]]; }
		break;
	default:
		for (int32 I = 0; I < 8; ++I) { B[I] = Corners[BinaryMap[I]]; }
		break;
	}

	// Mirrored input: swap the X and Y labels (bits 0 and 1) so the box is right-handed and its
	// faces wind outward. Corners 0, 3, 4 and 7 keep their places.
	if (RammsPOICube::Det(B[1] - B[0], B[2] - B[0], B[4] - B[0]) < 0.0)
	{
		Swap(B[1], B[2]);
		Swap(B[5], B[6]);
	}

	if (FVector::DistSquared(B[0], B[7]) < UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}

	OutBinaryCorners.Append(B, 8);
	return true;
}

// ── Component ───────────────────────────────────────────────────────────────

URammsPOICubeComponent::URammsPOICubeComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetCastShadow(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	for (FVector& C : LocalCorners)
	{
		C = FVector::ZeroVector;
	}
}

void URammsPOICubeComponent::OnRegister()
{
	Super::OnRegister();
	ApplyMaterials();
}

#if WITH_EDITOR
void URammsPOICubeComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	ApplyMaterials();
	if (bHasCube)
	{
		TArray<FBoxCorners> Boxes;
		TArray<int32> MaterialIds;
		BuildBoxes(Boxes, MaterialIds);
		RebuildMesh(Boxes, MaterialIds);
	}
}
#endif

void URammsPOICubeComponent::ApplyMaterials()
{
	auto Apply = [this](int32 Slot, UMaterialInterface* Base, TObjectPtr<UMaterialInstanceDynamic>& MID,
					 const FLinearColor& Colour)
	{
		if (!Base)
		{
			MID = nullptr;
			SetMaterial(Slot, nullptr);
			return;
		}
		if (!MID || MID->Parent != Base)
		{
			MID = UMaterialInstanceDynamic::Create(Base, this);
		}
		MID->SetVectorParameterValue(ColorParameterName, Colour);
		SetMaterial(Slot, MID);
	};
	Apply(0, FillMaterial, FillMID, FillColor);
	Apply(1, EdgeMaterial, EdgeMID, EdgeColor);
}

void URammsPOICubeComponent::SetCubeColors(FLinearColor InFillColor, FLinearColor InEdgeColor)
{
	FillColor = InFillColor;
	EdgeColor = InEdgeColor;
	if (FillMID)
	{
		FillMID->SetVectorParameterValue(ColorParameterName, FillColor);
	}
	if (EdgeMID)
	{
		EdgeMID->SetVectorParameterValue(ColorParameterName, EdgeColor);
	}
}

void URammsPOICubeComponent::SetCubeParts(bool bInShowFill, bool bInShowEdges)
{
	bShowFill = bInShowFill;
	bShowEdges = bInShowEdges;
	if (bHasCube && (bBuiltFill != bShowFill || bBuiltEdges != bShowEdges))
	{
		TArray<FBoxCorners> Boxes;
		TArray<int32> MaterialIds;
		BuildBoxes(Boxes, MaterialIds);
		RebuildMesh(Boxes, MaterialIds);
	}
}

bool URammsPOICubeComponent::UpdateCubeFromCorners(const TArray<FVector>& Corners)
{
	if (Corners.Num() != 8)
	{
		UE_LOG(LogRammsPOICube, Warning, TEXT("%s: UpdateCubeFromCorners needs 8 points, got %d."),
			*GetNameSafe(GetOwner()), Corners.Num());
		return false;
	}

	TArray<FVector> Local;
	Local.SetNumUninitialized(8);
	const FTransform& T = GetComponentTransform();
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector P = Corners[I] * InputScale;
		Local[I] = InputSpace == ERammsCubeInputSpace::World ? T.InverseTransformPosition(P) : P;
	}

	TArray<FVector> Ordered;
	if (!OrderCubeCorners(Local, CornerOrder, Ordered))
	{
		UE_LOG(LogRammsPOICube, Verbose, TEXT("%s: corners are not a usable box; keeping the last one."),
			*GetNameSafe(GetOwner()));
		return false;
	}
	for (int32 I = 0; I < 8; ++I)
	{
		LocalCorners[I] = Ordered[I];
	}
	bHasCube = true;

	TArray<FBoxCorners> Boxes;
	TArray<int32> MaterialIds;
	BuildBoxes(Boxes, MaterialIds);

	if (!bTopologyBuilt || bBuiltFill != bShowFill || bBuiltEdges != bShowEdges)
	{
		RebuildMesh(Boxes, MaterialIds);
	}
	else
	{
		MoveMesh(Boxes);
	}
	return true;
}

void URammsPOICubeComponent::ClearCube()
{
	bHasCube = false;
	bTopologyBuilt = false;
	QuadTriangles.Reset();
	QuadNormalElements.Reset();
	GetDynamicMesh()->EditMesh([](FDynamicMesh3& Mesh) { Mesh.Clear(); },
		EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
}

FVector URammsPOICubeComponent::GetCubeCenter() const
{
	FVector Sum = FVector::ZeroVector;
	for (const FVector& C : LocalCorners)
	{
		Sum += C;
	}
	return GetComponentTransform().TransformPosition(Sum / 8.0);
}

TArray<FVector> URammsPOICubeComponent::GetOrderedCorners() const
{
	TArray<FVector> Out;
	if (bHasCube)
	{
		const FTransform& T = GetComponentTransform();
		for (const FVector& C : LocalCorners)
		{
			Out.Add(T.TransformPosition(C));
		}
	}
	return Out;
}

// ── Geometry ────────────────────────────────────────────────────────────────

void URammsPOICubeComponent::BuildBoxes(TArray<FBoxCorners>& OutBoxes, TArray<int32>& OutMaterialIds) const
{
	OutBoxes.Reset();
	OutMaterialIds.Reset();
	const FVector* B = LocalCorners;

	if (bShowFill)
	{
		FBoxCorners& Box = OutBoxes.AddDefaulted_GetRef();
		for (int32 I = 0; I < 8; ++I)
		{
			Box.P[I] = B[I];
		}
		OutMaterialIds.Add(0);
	}

	if (!bShowEdges)
	{
		return;
	}

	// The box's own axes: the mean of each set of four parallel edges.
	FVector Axis[3];
	for (int32 K = 0; K < 3; ++K)
	{
		const int32 Bit = 1 << K;
		FVector Sum = FVector::ZeroVector;
		for (int32 C = 0; C < 8; ++C)
		{
			if ((C & Bit) == 0)
			{
				Sum += B[C | Bit] - B[C];
			}
		}
		Axis[K] = Sum.GetSafeNormal();
	}
	// A flat box has one zero axis; rebuild it from the other two, keeping it right-handed.
	for (int32 K = 0; K < 3; ++K)
	{
		if (Axis[K].IsNearlyZero())
		{
			Axis[K] = FVector::CrossProduct(Axis[(K + 1) % 3], Axis[(K + 2) % 3]).GetSafeNormal();
		}
	}

	const double Th = FMath::Max(EdgeThickness, 0.01f);
	for (int32 K = 0; K < 3; ++K)
	{
		const int32 Bit = 1 << K;
		for (int32 C = 0; C < 8; ++C)
		{
			if (C & Bit)
			{
				continue;
			}
			const FVector A = B[C];
			const FVector E = B[C | Bit];
			const double Len = FVector::Dist(A, E);
			FVector Dir = Len > UE_SMALL_NUMBER ? (E - A) / Len : Axis[K];
			if (Dir.IsNearlyZero())
			{
				Dir = FVector::ForwardVector;
			}

			// (Dir, P1, Dir x P1) is right-handed by construction, so the beam winds like the cube.
			FVector P1 = Axis[(K + 1) % 3] - Dir * FVector::DotProduct(Axis[(K + 1) % 3], Dir);
			if (!P1.Normalize())
			{
				FVector Unused;
				Dir.FindBestAxisVectors(P1, Unused);
			}
			const FVector P2 = FVector::CrossProduct(Dir, P1);

			// Extend each beam half a thickness past both corners so neighbouring beams close the joint.
			const FVector Origin = A - (Dir + P1 + P2) * (Th * 0.5);
			const FVector SX = Dir * (Len + Th), SY = P1 * Th, SZ = P2 * Th;

			FBoxCorners& Box = OutBoxes.AddDefaulted_GetRef();
			for (int32 I = 0; I < 8; ++I)
			{
				Box.P[I] = Origin + SX * double(I & 1) + SY * double((I >> 1) & 1) + SZ * double((I >> 2) & 1);
			}
			OutMaterialIds.Add(1);
		}
	}
}

void URammsPOICubeComponent::RebuildMesh(const TArray<FBoxCorners>& Boxes, const TArray<int32>& MaterialIds)
{
	const bool* Flips = RammsPOICube::FaceFlips();
	QuadTriangles.Reset();
	QuadNormalElements.Reset();

	GetDynamicMesh()->EditMesh(
		[&](FDynamicMesh3& Mesh)
		{
			Mesh.Clear();
			Mesh.EnableAttributes();
			Mesh.Attributes()->EnableMaterialID();
			FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
			FDynamicMeshUVOverlay* UVs = Mesh.Attributes()->PrimaryUV();
			FDynamicMeshMaterialAttribute* MatIds = Mesh.Attributes()->GetMaterialID();

			static const FVector2f QuadUV[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

			for (int32 BoxIdx = 0; BoxIdx < Boxes.Num(); ++BoxIdx)
			{
				int32 V[8];
				for (int32 I = 0; I < 8; ++I)
				{
					V[I] = Mesh.AppendVertex(FVector3d(Boxes[BoxIdx].P[I]));
				}

				for (int32 F = 0; F < 6; ++F)
				{
					int32 Ring[4];
					for (int32 K = 0; K < 4; ++K)
					{
						Ring[K] = RammsPOICube::Faces[F][Flips[F] ? 3 - K : K];
					}

					const int32 T0 = Mesh.AppendTriangle(V[Ring[0]], V[Ring[1]], V[Ring[2]]);
					const int32 T1 = Mesh.AppendTriangle(V[Ring[0]], V[Ring[2]], V[Ring[3]]);
					if (T0 < 0 || T1 < 0)
					{
						continue;
					}

					// Each face gets its own four normal elements, so normals stay hard at the edges.
					const FVector3f N = FVector3f(Mesh.GetTriNormal(T0));
					int32 NE[4], UVE[4];
					for (int32 K = 0; K < 4; ++K)
					{
						NE[K] = Normals->AppendElement(N);
						UVE[K] = UVs->AppendElement(QuadUV[K]);
					}
					Normals->SetTriangle(T0, FIndex3i(NE[0], NE[1], NE[2]));
					Normals->SetTriangle(T1, FIndex3i(NE[0], NE[2], NE[3]));
					UVs->SetTriangle(T0, FIndex3i(UVE[0], UVE[1], UVE[2]));
					UVs->SetTriangle(T1, FIndex3i(UVE[0], UVE[2], UVE[3]));
					MatIds->SetValue(T0, MaterialIds[BoxIdx]);
					MatIds->SetValue(T1, MaterialIds[BoxIdx]);

					QuadTriangles.Add(FIntVector2(T0, T1));
					QuadNormalElements.Add(FIntVector4(NE[0], NE[1], NE[2], NE[3]));
				}
			}
		},
		EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);

	bTopologyBuilt = true;
	bBuiltFill = bShowFill;
	bBuiltEdges = bShowEdges;
}

void URammsPOICubeComponent::MoveMesh(const TArray<FBoxCorners>& Boxes)
{
	// Same topology as RebuildMesh made: box b's corners are vertices 8b .. 8b+7. Posted as a
	// DeformationEdit so UDynamicMeshComponent updates the vertex buffers in place.
	GetDynamicMesh()->EditMesh(
		[&](FDynamicMesh3& Mesh)
		{
			if (Mesh.MaxVertexID() != Boxes.Num() * 8)
			{
				return;
			}
			for (int32 BoxIdx = 0; BoxIdx < Boxes.Num(); ++BoxIdx)
			{
				for (int32 I = 0; I < 8; ++I)
				{
					Mesh.SetVertex(BoxIdx * 8 + I, FVector3d(Boxes[BoxIdx].P[I]));
				}
			}
			FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
			for (int32 Q = 0; Q < QuadTriangles.Num(); ++Q)
			{
				const FVector3f N = FVector3f(Mesh.GetTriNormal(QuadTriangles[Q].X));
				const FIntVector4& E = QuadNormalElements[Q];
				Normals->SetElement(E.X, N);
				Normals->SetElement(E.Y, N);
				Normals->SetElement(E.Z, N);
				Normals->SetElement(E.W, N);
			}
		},
		EDynamicMeshChangeType::DeformationEdit,
		EDynamicMeshAttributeChangeFlags::VertexPositions | EDynamicMeshAttributeChangeFlags::NormalsTangents,
		false);
}

// ── Actor ───────────────────────────────────────────────────────────────────

ARammsPOICubeActor::ARammsPOICubeActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Cube = CreateDefaultSubobject<URammsPOICubeComponent>(TEXT("Cube"));
	RootComponent = Cube;
}
