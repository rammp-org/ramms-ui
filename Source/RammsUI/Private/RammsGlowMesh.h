// RammsGlowMesh.h
//
// A small triangle soup in world space with a colour (and opacity) per vertex, for effects drawn
// with M_ZoneGlow on a UProceduralMeshComponent (the guidance zones and the 3D boxes): quads, flat
// strips, camera-facing ribbons, and soft-edged glow ribbons. Private to RammsUI.

#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

struct FRammsGlowMesh
{
	TArray<FVector>		 Vertices;
	TArray<int32>		 Triangles;
	TArray<FLinearColor> Colours;

	void Reset()
	{
		Vertices.Reset();
		Triangles.Reset();
		Colours.Reset();
	}

	void Quad(const FVector& A, const FVector& B, const FVector& C, const FVector& D,
		const FLinearColor& CA, const FLinearColor& CB, const FLinearColor& CC, const FLinearColor& CD)
	{
		const int32 I = Vertices.Num();
		Vertices.Append({ A, B, C, D });
		Colours.Append({ CA, CB, CC, CD });
		Triangles.Append({ I, I + 1, I + 2, I, I + 2, I + 3 });
	}

	/** A flat strip on the floor from A to B, Width wide. */
	void Strip(const FVector& A, const FVector& B, float Width, const FLinearColor& Colour)
	{
		const FVector Side = FVector::CrossProduct((B - A).GetSafeNormal(), FVector::UpVector) * (Width * 0.5f);
		Quad(A - Side, B - Side, B + Side, A + Side, Colour, Colour, Colour, Colour);
	}

	/** The way across a line from A to B that faces Eye (or lies flat when it looks along the line). */
	static FVector Across(const FVector& A, const FVector& B, const FVector& Eye)
	{
		const FVector Dir = (B - A).GetSafeNormal();
		FVector		  Side = FVector::CrossProduct(Dir, Eye - (A + B) * 0.5).GetSafeNormal();
		if (Side.IsNearlyZero())
		{
			Side = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
		}
		if (Side.IsNearlyZero())
		{
			Side = FVector::RightVector;
		}
		return Side;
	}

	/** A solid line Width wide from A to B, turned to face Eye; colour CA at A fading to CB at B. */
	void Ribbon(const FVector& A, const FVector& B, float Width, const FLinearColor& CA, const FLinearColor& CB, const FVector& Eye)
	{
		const FVector Side = Across(A, B, Eye) * (Width * 0.5f);
		Quad(A - Side, B - Side, B + Side, A + Side, CA, CB, CB, CA);
	}

	/** A soft line: CA/CB along the middle, fading to nothing at its edges, Width wide. */
	void Glow(const FVector& A, const FVector& B, float Width, const FLinearColor& CA, const FLinearColor& CB, const FVector& Eye)
	{
		const FVector	   Side = Across(A, B, Eye) * (Width * 0.5f);
		const FLinearColor ZA(CA.R, CA.G, CA.B, 0.0f);
		const FLinearColor ZB(CB.R, CB.G, CB.B, 0.0f);
		Quad(A - Side, B - Side, B, A, ZA, ZB, CB, CA);
		Quad(A, B, B + Side, A + Side, CA, CB, ZB, ZA);
	}

	/**
	 * Put this mesh in Component's section Index. Everything here is quads, so two meshes with as many
	 * vertices have the same triangles: then only the vertices and colours are sent (UpdateMeshSection),
	 * which is far cheaper than making the section again, as CreateMeshSection does (it rebuilds the
	 * component's render state). An empty mesh clears the section, once. The colours are linear (no
	 * sRGB conversion) both ways: UpdateMeshSection_LinearColor converts by default and
	 * CreateMeshSection_LinearColor does not, which washed the colours out after the first tick.
	 */
	void ApplyTo(UProceduralMeshComponent& Component, int32 Index) const
	{
		const FProcMeshSection* Existing = Component.GetProcMeshSection(Index);
		const int32				Had = Existing ? Existing->ProcVertexBuffer.Num() : 0;
		if (Vertices.Num() == 0)
		{
			if (Had > 0)
			{
				Component.ClearMeshSection(Index);
			}
			return;
		}
		if (Had == Vertices.Num() && Existing->ProcIndexBuffer.Num() == Triangles.Num() && Existing->bSectionVisible)
		{
			Component.UpdateMeshSection_LinearColor(Index, Vertices, {}, {}, Colours, {}, /*bSRGBConversion*/ false);
		}
		else
		{
			Component.CreateMeshSection_LinearColor(Index, Vertices, Triangles, {}, {}, Colours, {}, /*bCreateCollision*/ false,
				/*bSRGBConversion*/ false);
		}
	}

	/** Where Time is in a cycle Period long, 0 to 1. In doubles: a float clock loses its fraction after days. */
	static float Cycle(double Time, double Period)
	{
		const double Safe = FMath::Max(Period, 1e-3);
		return static_cast<float>(FMath::Fmod(Time, Safe) / Safe);
	}

	/** A sine wave at Rate cycles a second, -1 to 1. */
	static float Wave(double Time, double Rate)
	{
		return FMath::Sin(Cycle(Time, 1.0 / FMath::Max(Rate, 1e-3)) * 2.0f * UE_PI);
	}
};
