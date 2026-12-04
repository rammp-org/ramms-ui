// RammsProjectionDomeComponent.cpp

#include "RammsProjectionDomeComponent.h"

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "RammsUserSettings.h"

URammsProjectionDomeComponent::URammsProjectionDomeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void URammsProjectionDomeComponent::OnRegister()
{
	Super::OnRegister();
	const UWorld* World = GetWorld();
	const bool	  bGame = World && World->IsGameWorld();
	Apply(bGame && bHeightFromSettings ? URammsUserSettings::Get()->EllipsoidTopHeightCM : HeightCM);
}

void URammsProjectionDomeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	Apply(bHeightFromSettings ? URammsUserSettings::Get()->EllipsoidTopHeightCM : HeightCM);
}

void URammsProjectionDomeComponent::Apply(float Height)
{
	Height = FMath::Max(0.0f, Height);
	const bool bOpen = Height < 0.5f;

	// The mesh's own top (cm above its origin, the rim), and the parent's vertical scale: the top is
	// meant to be Height world centimetres above the rim.
	const UStaticMesh* Mesh = GetStaticMesh();
	const float		   MeshTop = Mesh ? Mesh->GetBoundingBox().Max.Z : 0.0f;
	const USceneComponent* Parent = GetAttachParent();
	const float		   ParentScaleZ = Parent ? FMath::Abs(Parent->GetComponentScale().Z) : 1.0f;
	if (!bOpen && MeshTop > KINDA_SMALL_NUMBER && ParentScaleZ > KINDA_SMALL_NUMBER)
	{
		const float ScaleZ = Height / (MeshTop * ParentScaleZ);
		FVector		Scale = GetRelativeScale3D();
		if (!FMath::IsNearlyEqual(Scale.Z, ScaleZ, 1e-4f))
		{
			Scale.Z = ScaleZ;
			SetRelativeScale3D(Scale);
		}
	}
	AppliedHeightCM = bOpen ? 0.0f : Height;

	const bool bHidden = bOpen || (bFollowParentHidden && Parent && Parent->bHiddenInGame);
	if (bHiddenInGame != bHidden)
	{
		SetHiddenInGame(bHidden);
	}
}
