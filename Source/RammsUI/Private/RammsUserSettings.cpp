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

void URammsUserSettings::ResetToDefaults()
{
	// Spelled out rather than copied from another object: this object IS the CDO (it holds the
	// config), and a fresh one would copy the loaded values from it, not the declared defaults. Keep
	// these in step with the initializers in the header.
	ProjectionMethod = ERammsProjectionMethod::Depth3D;
	bProjectionChosen = false;
	DetectionBoxHoldSeconds = -1.0f;
	bFadeAgingDetectionBoxes = true;
	bShowDetectionLabels = true;
	InterfaceScale = 1.0f;
}

const TArray<float>& URammsUserSettings::GetHoldSteps()
{
	// Fine steps where a difference shows (a box lingering 2 s or 5 s), coarse ones beyond, and
	// "always" last, so one slider covers both a tight cut-off and the old behaviour.
	static const TArray<float> Steps = { 0.0f, 1.0f, 2.0f, 3.0f, 5.0f, 10.0f, 15.0f, 20.0f, 30.0f, 45.0f, 60.0f, 90.0f, 120.0f, -1.0f };
	return Steps;
}
