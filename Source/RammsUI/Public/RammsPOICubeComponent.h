// RammsPOICubeComponent.h
//
// Draws a camera POI's 3D box from the 8 corner points the bridge sends, as a real mesh (fill +
// edge beams) on a UDynamicMeshComponent -- the same UDynamicMesh object Geometry Script nodes work
// on, so Blueprint can keep editing it with Geometry Script after this builds it.
//
// WHY NOT A GEOMETRY SCRIPT GRAPH THAT CALLS "Append Box" EVERY PUSH: that throws the mesh away and
// rebuilds the render buffers each update. Here the topology (104 vertices, 156 triangles) is built
// once; every later UpdateCubeFromCorners only moves the vertices and refreshes normals, and is
// posted to the component as a DeformationEdit, which takes UDynamicMeshComponent's fast path
// (vertex buffer update, no proxy rebuild). Spawning one actor per POI and calling Update on it
// every push is the intended use.
//
// CORNER ORDER
// ------------
// Internally every box is held in BINARY order: corner index i has bit 0 = +X edge, bit 1 = +Y edge,
// bit 2 = +Z edge from corner 0, where X/Y/Z are the box's OWN edge directions (not world axes):
//
//          6 ---------- 7            0 = (0,0,0)   4 = (0,0,1)
//         /|           /|            1 = (1,0,0)   5 = (1,0,1)
//        4 ---------- 5 |            2 = (0,1,0)   6 = (0,1,1)
//        | |          | |            3 = (1,1,0)   7 = (1,1,1)
//        | 2 ---------|-3
//        |/           |/        Z
//        0 ---------- 1         | Y
//                               |/__ X
//
// What the producer sends is read according to CornerOrder:
//
//   Auto (default)   Any order. Corner 0 is the first point; each way of picking three other
//                    points as its edges predicts where the other four corners must be, and the
//                    pick that predicts them best wins. Robust to noise and to long thin boxes,
//                    where "nearest three points are the edges" fails. 840 tiny tests per update.
//   BottomTopRings   0-3 go round the bottom face, 4-7 round the top, and point i+4 is directly
//                    above point i. (Objectron/most "draw a 3D box" code without a centre point.)
//   BinaryXYZ        The diagram above.
//   Open3D           OrientedBoundingBox.get_box_points(): 0 (-,-,-) 1 (+,-,-) 2 (-,+,-)
//                    3 (-,-,+) 4 (+,+,+) 5 (-,+,+) 6 (+,-,+) 7 (+,+,-).
//
// Pick an explicit order once the bridge's is agreed and Auto has nothing to guess; Auto is there
// so drawing works before that conversation happens. Mirrored input (e.g. a right-handed ROS frame
// converted by negating Y) is detected and relabelled, so faces always wind outward.
//
// UNITS AND FRAME: the points are scaled by InputScale (set 100 for metres -> cm) and, when
// InputSpace is World, transformed into this component's space. Converting the producer's frame
// (camera optical / ROS world) to Unreal is NOT done here -- that is RammsDetectionWorldMarkers'
// job, and doing it twice in two places is how they come to disagree.
//
// MATERIALS: slot 0 = fill, slot 1 = edges. Each gets a dynamic instance with the vector parameter
// named by ColorParameterName set to FillColor / EdgeColor. A translucent unlit material with a
// "Color" parameter driving Emissive and Opacity (= Color.A) is what this was written for.

#pragma once

#include "Components/DynamicMeshComponent.h"
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RammsPOICubeComponent.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;

/** How the 8 points given to UpdateCubeFromCorners are ordered. See the header comment. */
UENUM(BlueprintType)
enum class ERammsCubeCornerOrder : uint8
{
	/** Work the order out from the geometry. Any order is accepted. */
	Auto,
	/** 0-3 round the bottom face, 4-7 round the top, i+4 directly above i. */
	BottomTopRings,
	/** Index bits: bit0 = +X edge, bit1 = +Y edge, bit2 = +Z edge. */
	BinaryXYZ,
	/** Open3D OrientedBoundingBox.get_box_points(). */
	Open3D
};

/** Which space the corner points are in. */
UENUM(BlueprintType)
enum class ERammsCubeInputSpace : uint8
{
	/** World space; converted into this component's space on every update. */
	World,
	/** Already relative to this component. */
	Local
};

/**
 * A POI's oriented 3D box, drawn as a mesh from 8 corner points and cheap to update every push.
 */
UCLASS(ClassGroup = (RAMMS), meta = (BlueprintSpawnableComponent))
class RAMMSUI_API URammsPOICubeComponent : public UDynamicMeshComponent
{
	GENERATED_BODY()

public:
	URammsPOICubeComponent();

	/**
	 * Draw the box, or move it if it is already drawn. Needs exactly 8 points (order: CornerOrder).
	 * The first call builds the mesh; later calls only move vertices, so call it on every push.
	 * Returns false (and leaves the last good box in place) when the points are not a usable box.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|POI Cube")
	bool UpdateCubeFromCorners(const TArray<FVector>& Corners);

	/** Remove the box. The next UpdateCubeFromCorners builds it again. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|POI Cube")
	void ClearCube();

	/** True after a successful UpdateCubeFromCorners and before ClearCube. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|POI Cube")
	bool HasCube() const { return bHasCube; }

	/** Centre of the last box drawn, in world space. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|POI Cube")
	FVector GetCubeCenter() const;

	/** The last box's corners in world space, in BINARY order (see header), whatever order they came in. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|POI Cube")
	TArray<FVector> GetOrderedCorners() const;

	/** Change the fill and edge colours (sets ColorParameterName on both material instances). */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|POI Cube")
	void SetCubeColors(FLinearColor InFillColor, FLinearColor InEdgeColor);

	/** Show or hide the fill and the edges. Changing either rebuilds the mesh once. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|POI Cube")
	void SetCubeParts(bool bInShowFill, bool bInShowEdges);

	/**
	 * Reorder 8 corners from Order into BINARY order (bit0 = +X, bit1 = +Y, bit2 = +Z edge), with
	 * the X/Y/Z edges forming a right-handed set so the box is never mirrored. Usable on its own,
	 * e.g. to find a POI's top face (indices 4-7 after a Z-up producer) without drawing anything.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|POI Cube")
	static bool OrderCubeCorners(const TArray<FVector>& Corners, ERammsCubeCornerOrder Order,
		TArray<FVector>& OutBinaryCorners);

	/** How the incoming 8 points are ordered. Auto accepts any order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|POI Cube")
	ERammsCubeCornerOrder CornerOrder = ERammsCubeCornerOrder::Auto;

	/** World: points are world positions. Local: points are relative to this component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|POI Cube")
	ERammsCubeInputSpace InputSpace = ERammsCubeInputSpace::World;

	/** Multiplies every point before use. 100 when the producer sends metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|POI Cube")
	float InputScale = 1.0f;

	/** Draw the box's faces (material slot 0). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	bool bShowFill = true;

	/** Draw the box's 12 edges as thin beams (material slot 1). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	bool bShowEdges = true;

	/** Edge beam thickness, in this component's units (cm unless scaled). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|POI Cube", meta = (ClampMin = "0.01"))
	float EdgeThickness = 1.0f;

	/** Material for the faces. Translucent unlit with a Color parameter is the intent. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	TObjectPtr<UMaterialInterface> FillMaterial;

	/** Material for the edges. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	TObjectPtr<UMaterialInterface> EdgeMaterial;

	/** Vector parameter on both materials that receives FillColor / EdgeColor. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	FName ColorParameterName = TEXT("Color");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	FLinearColor FillColor = FLinearColor(0.1f, 0.6f, 1.0f, 0.2f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	FLinearColor EdgeColor = FLinearColor(0.1f, 0.6f, 1.0f, 1.0f);

protected:
	virtual void OnRegister() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	/** 8 corners of one box, binary order. The cube itself plus one per edge beam. */
	struct FBoxCorners
	{
		FVector P[8];
	};

	void ApplyMaterials();
	void BuildBoxes(TArray<FBoxCorners>& OutBoxes, TArray<int32>& OutMaterialIds) const;
	void RebuildMesh(const TArray<FBoxCorners>& Boxes, const TArray<int32>& MaterialIds);
	void MoveMesh(const TArray<FBoxCorners>& Boxes);

	/** Last accepted corners, component space, binary order, right-handed. */
	FVector LocalCorners[8];
	bool bHasCube = false;

	/** Set when the mesh topology matches the current bShowFill / bShowEdges. */
	bool bTopologyBuilt = false;
	bool bBuiltFill = false;
	bool bBuiltEdges = false;

	/** Per quad face: its two triangles and its four normal elements, for the fast update. */
	TArray<FIntVector2> QuadTriangles;
	TArray<FIntVector4> QuadNormalElements;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FillMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> EdgeMID;
};

/**
 * One POI box standing in the world. Spawn one per POI and call
 * Cube->UpdateCubeFromCorners on each push; destroy it when the POI goes away.
 */
UCLASS(ClassGroup = (RAMMS))
class RAMMSUI_API ARammsPOICubeActor : public AActor
{
	GENERATED_BODY()

public:
	ARammsPOICubeActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "RAMMS|POI Cube")
	TObjectPtr<URammsPOICubeComponent> Cube;
};
