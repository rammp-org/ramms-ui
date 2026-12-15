// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RammsControlSink.h"
#include "RammsControlSurfaceProvider.h"
#include "RammsControlTypes.h"
#include "RammsThemePreviewRobot.generated.h"

/**
 * A stand-in robot for the theme editor's preview: a robot's control surface as it was captured in PIE (its
 * controls, their values and status texts), answering the panel as the robot would. Sliders move, choices
 * step and switches flip; nothing is driven.
 *
 * The JSON ("ramms-control-surface/1"): {"format", "surface": FRammsControlSurface, "values": {id: number},
 * "texts": {id: string}}. Capture writes it (RammsThemePreview::CaptureFromPIE); the plugin carries one of
 * RAMMP Gen1 (Resources/ThemePreview/PreviewRobot.json) for when none was captured.
 */
UCLASS(Transient)
class URammsThemePreviewRobot : public UObject, public IRammsControlSurfaceProvider, public IRammsControlSink
{
	GENERATED_BODY()

public:
	static constexpr const TCHAR* Format = TEXT("ramms-control-surface/1");

	/** Read a capture. False (and Error says why) when the file is missing or not one. */
	bool Load(const FString& Path, FString& Error);

	/** Describe Source (a robot in a game world) as a capture's JSON. */
	static FString Capture(UObject* Source);

	/** A capture made of every kind of control, for a project with no robot to capture. */
	void MakeSample();

	FString LoadedFrom;

	// IRammsControlSurfaceProvider
	virtual FRammsControlSurface GetControlSurface_Implementation() const override { return Surface; }
	virtual int32				 GetControlSurfaceVersion_Implementation() const override { return 1; }

	// IRammsControlSink
	virtual bool				SetAxis_Implementation(FName Id, float Value, ERammsControlSource Source) override;
	virtual bool				TriggerAction_Implementation(FName Id, ERammsControlSource Source) override;
	virtual bool				ReleaseAxis_Implementation(FName Id, ERammsControlSource Source) override;
	virtual float				GetAxisValue_Implementation(FName Id) const override;
	virtual ERammsControlSource GetAxisOwner_Implementation(FName Id) const override { return ERammsControlSource::Script; }
	virtual bool				GetAxisTarget_Implementation(FName Id, float& OutTarget) const override;
	virtual bool				GetAxisText_Implementation(FName Id, FText& OutText) const override;

private:
	UPROPERTY()
	FRammsControlSurface Surface;

	TMap<FName, float>	 Values;
	TMap<FName, FString> Texts;
};
