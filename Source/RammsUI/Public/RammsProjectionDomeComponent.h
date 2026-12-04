// RammsProjectionDomeComponent.h
//
// The top half of a projection ellipsoid, as high as the operator sets it
// (URammsUserSettings::EllipsoidTopHeightCM, the panel's "Ellipsoid top height").
//
// A projection ellipsoid is two meshes facing in: a bowl (StaticMeshes/half_ellipsoid, open at
// the top, its rim at its origin) and, attached to it at the rim, this component with the top
// half (StaticMeshes/ellipsoid_top, the bowl mirrored up). Cameras that see above their own height,
// such as the fisheyes, are drawn on the top half; from outside, its near side faces away and is
// culled, so the robot stays in view.
//
// Each frame the component stretches itself vertically so that its top is the setting's height
// above the rim (in world centimetres, whatever its parent's scale), hides itself at 0 (a bowl, as
// before the top half existed), and otherwise follows its parent's hidden state: a level that
// hides the ellipsoid with SetHiddenInGame (BP_CameraProjection does, without propagating it)
// hides its top too.

#pragma once

#include "Components/StaticMeshComponent.h"
#include "CoreMinimal.h"
#include "RammsProjectionDomeComponent.generated.h"

UCLASS(ClassGroup = (Ramms), meta = (BlueprintSpawnableComponent))
class RAMMSUI_API URammsProjectionDomeComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	URammsProjectionDomeComponent();

	/** Take the height from the setting; off: keep HeightCM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ramms|Projection")
	bool bHeightFromSettings = true;

	/** The top's height above the rim, in cm, while bHeightFromSettings is off (and in the editor's preview). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ramms|Projection", meta = (ClampMin = "0", Units = "cm"))
	float HeightCM = 100.0f;

	/** Hide with the component this is attached to (SetHiddenInGame on the ellipsoid's bowl). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ramms|Projection")
	bool bFollowParentHidden = true;

	/** The height the top is at now, in cm above the rim (0 while it is hidden for the setting). */
	UFUNCTION(BlueprintPure, Category = "Ramms|Projection")
	float GetAppliedHeightCM() const { return AppliedHeightCM; }

protected:
	virtual void OnRegister() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	/** Stretch and show or hide for Height (cm). */
	void Apply(float Height);

	float AppliedHeightCM = -1.0f;
};
