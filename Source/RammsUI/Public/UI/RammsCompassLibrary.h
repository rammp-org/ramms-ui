// RammsCompassLibrary.h
//
// Turn a UI element into a compass: rotate it so it points at a spot on screen.
//
// Screen space on purpose. A POI is a point on the camera image, not a world location, so the
// direction that means anything to the person is "from this needle to that marker", which is what
// these functions measure. Both points are taken in absolute (window) space, so the compass and its
// target can sit in different widgets -- a panel and the POI layer -- and still agree.
//
// Angles are degrees, clockwise from straight up, which is the convention of a widget's Render
// Transform Angle: 0 points up, 90 right, 180 down, -90 left. Art that does not point up at zero
// rotation (an arrow drawn pointing right, say) takes an Angle Offset that turns it to match:
// -90 for an arrow drawn pointing right, 90 for one drawn pointing left, 180 for one drawn down.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RammsCompassLibrary.generated.h"

class UWidget;

UCLASS()
class RAMMSUI_API URammsCompassLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * The centre of a widget in absolute (window) space, from its last painted geometry.
	 * False before the widget has been laid out once (its first frame on screen).
	 */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Compass")
	static bool GetWidgetAbsoluteCenter(const UWidget* Widget, FVector2D& OutAbsoluteCenter);

	/**
	 * Angle from the centre of From to an absolute point, clockwise from up, in degrees (-180..180).
	 * False if From has not been laid out yet or the point is at its centre.
	 */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Compass")
	static bool GetScreenAngleToPoint(const UWidget* From, FVector2D AbsoluteTarget, float& OutAngleDegrees);

	/** Angle from the centre of From to the centre of To. Same rules as Get Screen Angle To Point. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Compass")
	static bool GetScreenAngleToWidget(const UWidget* From, const UWidget* To, float& OutAngleDegrees);

	/**
	 * Set Compass's Render Transform Angle to TargetAngle + AngleOffset.
	 *
	 * With InterpSpeed > 0 and the frame's DeltaTime, it eases toward the target instead of snapping,
	 * always the short way round, so a target crossing straight down does not spin the needle a full
	 * turn. InterpSpeed 0 (or DeltaTime 0) snaps. Rotates about the widget's Render Transform Pivot,
	 * which is its centre by default.
	 *
	 * @return The angle that was set.
	 */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Compass", meta = (AdvancedDisplay = "DeltaTime,InterpSpeed"))
	static float RotateCompassToAngle(
		UWidget* Compass, float TargetAngle, float AngleOffset = 0.0f, float DeltaTime = 0.0f, float InterpSpeed = 0.0f);

	/** Point Compass at an absolute screen point. False (compass left as it was) if no angle could be taken. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Compass", meta = (AdvancedDisplay = "DeltaTime,InterpSpeed"))
	static bool PointCompassAtPoint(UWidget* Compass, FVector2D AbsoluteTarget, float AngleOffset = 0.0f,
		float DeltaTime = 0.0f, float InterpSpeed = 0.0f);

	/** Point Compass at another widget's centre. False (compass left as it was) if no angle could be taken. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Compass", meta = (AdvancedDisplay = "DeltaTime,InterpSpeed"))
	static bool PointCompassAtWidget(UWidget* Compass, const UWidget* Target, float AngleOffset = 0.0f,
		float DeltaTime = 0.0f, float InterpSpeed = 0.0f);
};
