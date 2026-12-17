// RammsUserSettings.cpp

#include "RammsUserSettings.h"

#include "Misc/ConfigCacheIni.h"

URammsUserSettings::URammsUserSettings()
{
}

void URammsUserSettings::Save()
{
	// GGameUserSettingsIni, explicitly: a bare SaveConfig() writes the file in the editor but not in a
	// packaged game (as URammsHUDLayoutUserSettings found).
	SaveConfig(CPF_Config, *GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

bool URammsUserSettings::UpgradeDefaults()
{
	if (DefaultsVersion >= CurrentDefaultsVersion)
	{
		return false;
	}
	bool bChanged = false;
	auto Upgrade = [&bChanged](auto& Value, auto Old, auto New) {
		if (Value == Old)
		{
			Value = New;
			bChanged = true;
		}
	};
	if (DefaultsVersion < 1)
	{
		// 1: the 3D depth limits and detail set (they were the scene's own), small square points.
		Upgrade(PGMMaxEdgeStretchCM, -1.0f, 3.0f);
		Upgrade(PGMMinDepthCM, -1.0f, 5.0f);
		Upgrade(PGMMaxDepthCM, -1.0f, 300.0f);
		Upgrade(PGMDecimation, -1, 1);
		Upgrade(PointSizeCM, 2.0f, 0.75f);
		Upgrade(bRoundPoints, true, false);
	}
	if (DefaultsVersion < 2)
	{
		// 2: the depth view reaches 6 m (15% of a real recording's depth was past 3 m), and the
		// point cloud and splats use every depth pixel.
		Upgrade(PGMMaxDepthCM, 300.0f, 600.0f);
		Upgrade(PointDecimation, 2, 1);
	}
	if (DefaultsVersion < 3)
	{
		// 3: splats are "3D depth" (bLegacyDepthView off), no longer a method of their own.
		Upgrade(ProjectionMethod, ERammsProjectionMethod::Splats, ERammsProjectionMethod::Depth3D);
	}
	DefaultsVersion = CurrentDefaultsVersion;
	return bChanged;
}

void URammsUserSettings::ResetToDefaults()
{
	DefaultsVersion = CurrentDefaultsVersion;
	// Spelled out rather than copied from another object: this object IS the CDO (it holds the
	// config), and a fresh one would copy the loaded values from it, not the declared defaults. Keep
	// these in step with the initializers in the header.
	ProjectionMethod = ERammsProjectionMethod::Depth3D;
	bLegacyDepthView = false;
	bProjectionChosen = false;
	PGMMaxEdgeStretchCM = 3.0f;
	PGMMinDepthCM = 5.0f;
	PGMMaxDepthCM = 600.0f;
	PGMDecimation = 1;
	bDepthViewLighting = false;
	PointSizeCM = 0.75f;
	PointDecimation = 1;
	PointColorMode = ERammsPointColorMode::Camera;
	bRoundPoints = false;
	PointFadeStartCM = -1.0f;
	PointFadeLengthCM = 100.0f;
	PointSizeDistanceScale = 0.0f;
	DetectionBoxHoldSeconds = -1.0f;
	bFadeAgingDetectionBoxes = true;
	bShowDetectionLabels = true;
	InterfaceScale = 1.0f;
	bDarkBackground = false;
	DetectionBoxStyle = ERammsEffectStyle::Clean;
	ZoneStyle = ERammsEffectStyle::Clean;
	MapStyle = ERammsMapStyle::Colour;
	MapColourAmount = 0.3f;
	MapFlatHue = -1.0f;
	MapFlatOpacity = 1.0f;
	OrbitPointAheadCM = 0.0f;
	bTurntable = false;
	TurntableDegreesPerSecond = 0.75f;
	bDepthSheetCameraImage = true;
	bShowMap = true;
	bMapTwoSided = false;
	EllipsoidTopHeightCM = 100.0f;
	PlaneSizeCM = 1000.0f;
	bShowViewButton = true;
	bShowCameraPoses = false;
	bShowZoomButton = true;
	bShowArmControls = false;
	bDoubleTapDragZoom = true;
	bTapOffToDeselect = true;
	bRobotControlsCameraOverlay = false;
	CameraOverlayFit = ERammsCameraOverlayFit::Fill;
}

const TArray<float>& URammsUserSettings::GetMapColourSteps()
{
	static const TArray<float> Steps = { 0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetMapFlatOpacitySteps()
{
	static const TArray<float> Steps = { 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetMapFlatHueSteps()
{
	static const TArray<float> Steps = [] {
		TArray<float> Out = { -1.0f };
		for (int32 Hue = 0; Hue < 360; Hue += 15)
		{
			Out.Add(static_cast<float>(Hue));
		}
		return Out;
	}();
	return Steps;
}

const TArray<float>& URammsUserSettings::GetHoldSteps()
{
	// Fine steps where a difference shows (a box lingering 2 s or 5 s), coarse ones beyond, and
	// "always" last, so one slider covers both a tight cut-off and the old behaviour.
	static const TArray<float> Steps = { 0.0f, 1.0f, 2.0f, 3.0f, 5.0f, 10.0f, 15.0f, 20.0f, 30.0f, 45.0f, 60.0f, 90.0f, 120.0f, -1.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPGMStretchSteps()
{
	// Fine where the depth camera's own noise sits (a few cm), coarse beyond: at a metre or more
	// nearly nothing is dropped any more.
	static const TArray<float> Steps = { 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 12.0f, 15.0f, 20.0f, 25.0f, 30.0f, 40.0f, 50.0f, 75.0f, 100.0f, 150.0f, 200.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPointSizeSteps()
{
	static const TArray<float> Steps = { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPointFadeStartSteps()
{
	// "Off" last: it is the farthest a fade could start.
	static const TArray<float> Steps = { 50.0f, 75.0f, 100.0f, 125.0f, 150.0f, 200.0f, 250.0f, 300.0f, 400.0f, 500.0f, 600.0f, 800.0f, -1.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPointFadeLengthSteps()
{
	static const TArray<float> Steps = { 10.0f, 25.0f, 50.0f, 75.0f, 100.0f, 150.0f, 200.0f, 300.0f, 400.0f, 500.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPointDistanceScaleSteps()
{
	static const TArray<float> Steps = { 0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f, 1.25f, 1.5f, 2.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetEllipsoidTopHeightSteps()
{
	static const TArray<float> Steps = { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f, 125.0f, 150.0f, 175.0f, 200.0f, 250.0f, 300.0f, 400.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPlaneSizeSteps()
{
	static const TArray<float> Steps = { 200.0f, 300.0f, 400.0f, 500.0f, 600.0f, 800.0f, 1000.0f, 1200.0f, 1500.0f, 2000.0f, 2500.0f, 3000.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetOrbitPointAheadSteps()
{
	// Behind the chair (negative) to ahead of it, through "at the chair" (0).
	static const TArray<float> Steps = { -200.0f, -150.0f, -120.0f, -100.0f, -90.0f, -80.0f, -70.0f, -60.0f, -50.0f, -40.0f, -30.0f, -20.0f, -10.0f,
		0.0f, 10.0f, 20.0f, 30.0f, 40.0f, 50.0f, 60.0f, 70.0f, 80.0f, 90.0f, 100.0f, 120.0f, 150.0f, 200.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetTurntableSpeedSteps()
{
	// Fine at the slow end, where a recording sits (a turn in several minutes), coarse up to a quick
	// spin for a look all round.
	static const TArray<float> Steps = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 10.0f, 20.0f, 30.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPGMMinDepthSteps()
{
	// Up to 1 m and the far limit's from 1.5 m, so the near limit can never pass the far one.
	static const TArray<float> Steps = { 0.0f, 5.0f, 10.0f, 15.0f, 20.0f, 30.0f, 40.0f, 50.0f, 60.0f, 80.0f, 100.0f };
	return Steps;
}

const TArray<float>& URammsUserSettings::GetPGMMaxDepthSteps()
{
	static const TArray<float> Steps = { 150.0f, 200.0f, 250.0f, 300.0f, 400.0f, 500.0f, 600.0f, 800.0f, 1000.0f, 1200.0f, 1500.0f, 2000.0f };
	return Steps;
}
