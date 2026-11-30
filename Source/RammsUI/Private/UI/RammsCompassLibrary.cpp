// RammsCompassLibrary.cpp

#include "UI/RammsCompassLibrary.h"

#include "Components/Widget.h"

bool URammsCompassLibrary::GetWidgetAbsoluteCenter(const UWidget* Widget, FVector2D& OutAbsoluteCenter)
{
	if (!Widget)
	{
		return false;
	}
	const FGeometry& Geometry = Widget->GetCachedGeometry();
	if (Geometry.GetLocalSize().IsNearlyZero())
	{
		// Not laid out yet: the geometry is a default one at the window origin, and an angle taken
		// from it would point the needle somewhere confident and wrong for a frame.
		return false;
	}
	OutAbsoluteCenter = Geometry.GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
	return true;
}

bool URammsCompassLibrary::GetScreenAngleToPoint(const UWidget* From, FVector2D AbsoluteTarget, float& OutAngleDegrees)
{
	FVector2D Center;
	if (!GetWidgetAbsoluteCenter(From, Center))
	{
		return false;
	}
	const FVector2D Delta = AbsoluteTarget - Center;
	if (Delta.IsNearlyZero(0.5))
	{
		return false; // on top of the needle: there is no direction to point in
	}
	// Screen Y grows downward, so "up" is -Y. atan2(x, -y) is then 0 for up and grows clockwise,
	// which is the direction a positive Render Transform Angle turns a widget.
	OutAngleDegrees = FMath::RadiansToDegrees(FMath::Atan2(Delta.X, -Delta.Y));
	return true;
}

bool URammsCompassLibrary::GetScreenAngleToWidget(const UWidget* From, const UWidget* To, float& OutAngleDegrees)
{
	FVector2D Target;
	return GetWidgetAbsoluteCenter(To, Target) && GetScreenAngleToPoint(From, Target, OutAngleDegrees);
}

float URammsCompassLibrary::RotateCompassToAngle(
	UWidget* Compass, float TargetAngle, float AngleOffset, float DeltaTime, float InterpSpeed)
{
	if (!Compass)
	{
		return 0.0f;
	}
	const float Target = FMath::UnwindDegrees(TargetAngle + AngleOffset);
	float		NewAngle = Target;
	if (InterpSpeed > 0.0f && DeltaTime > 0.0f)
	{
		// The short way round: from 170 to -170 is 20 degrees, not 340.
		const float Current = Compass->GetRenderTransformAngle();
		const float Step = FMath::FindDeltaAngleDegrees(Current, Target);
		NewAngle = FMath::UnwindDegrees(Current + Step * FMath::Clamp(DeltaTime * InterpSpeed, 0.0f, 1.0f));
	}
	Compass->SetRenderTransformAngle(NewAngle);
	return NewAngle;
}

bool URammsCompassLibrary::PointCompassAtPoint(
	UWidget* Compass, FVector2D AbsoluteTarget, float AngleOffset, float DeltaTime, float InterpSpeed)
{
	float Angle = 0.0f;
	if (!GetScreenAngleToPoint(Compass, AbsoluteTarget, Angle))
	{
		return false;
	}
	RotateCompassToAngle(Compass, Angle, AngleOffset, DeltaTime, InterpSpeed);
	return true;
}

bool URammsCompassLibrary::PointCompassAtWidget(
	UWidget* Compass, const UWidget* Target, float AngleOffset, float DeltaTime, float InterpSpeed)
{
	FVector2D TargetCenter;
	return GetWidgetAbsoluteCenter(Target, TargetCenter)
		&& PointCompassAtPoint(Compass, TargetCenter, AngleOffset, DeltaTime, InterpSpeed);
}
