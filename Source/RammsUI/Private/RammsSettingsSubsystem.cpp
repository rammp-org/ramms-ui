// RammsSettingsSubsystem.cpp

#include "RammsSettingsSubsystem.h"

#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsUIEventTypes.h"
#include "RammsUISubsystem.h"
#include "TimerManager.h"
#include "UI/RammsDetectionWorldLabels.h"
#include "UI/RammsSettingsPanel.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SViewport.h"
#include "Components/Widget.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsSettings, Log, All);

namespace RammsSettings
{
	/**
	 * The project's own ApplicationScale (DefaultEngine.ini), taken the first time the operator's
	 * size is applied. The operator's value multiplies it rather than replacing it, so a project that
	 * ships at 1.2 stays at 1.2 x the operator's choice. Process-wide because the settings object it
	 * belongs to is too.
	 */
	static TOptional<float> BaseApplicationScale;

	/** Delay after the world starts before the settings are applied: long enough for the level's
	 *  Blueprints to have bound their custom-event handlers in BeginPlay. */
	static constexpr float StartApplyDelaySeconds = 0.5f;

	static void BroadcastBool(URammsUISubsystem* UI, const TCHAR* EventName, bool bEnabled)
	{
		FRammsUIEvent Event;
		Event.EventName = FName(EventName);
		Event.bEnabled = bEnabled;
		UI->BroadcastCustomUIEvent(Event);
	}

#if !UE_BUILD_SHIPPING
	// Test input for scripts (ramms.UI.Tap, ramms.UI.TapWidget), where nothing can move the real mouse.

	/** Click at an absolute (desktop) Slate position: move, down, up, as a mouse would. */
	static void TapAbsolute(UWorld* World, const FVector2D& Screen)
	{
		if (!World || !World->GetGameViewport() || !FSlateApplication::IsInitialized())
		{
			return;
		}
		TSharedPtr<SWindow> Window = World->GetGameViewport()->GetWindow();
		if (!Window.IsValid())
		{
			return;
		}
		const TSet<FKey>   Pressed = { EKeys::LeftMouseButton };
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.ProcessMouseMoveEvent(FPointerEvent(0, Screen, Screen, TSet<FKey>(), FKey(), 0.0f, FModifierKeysState()));
		Slate.ProcessMouseButtonDownEvent(Window->GetNativeWindow(), FPointerEvent(0, Screen, Screen, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
		Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, Screen, Screen, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
	}

	/**
	 * Click at a point of the game viewport, in its pixels, through Slate, so the widget that takes it
	 * is whichever one a real click there would reach. For testing the HUD from a script, where
	 * nothing can move the real mouse.
	 */
	static void TapViewport(UWorld* World, const FVector2D& Pixel)
	{
		TSharedPtr<SViewport> ViewportWidget = World && World->GetGameViewport() ? World->GetGameViewport()->GetGameViewportWidget() : nullptr;
		if (!ViewportWidget.IsValid())
		{
			return;
		}
		const FGeometry& Geometry = ViewportWidget->GetTickSpaceGeometry();
		// The viewport's local space is its pixels divided by the window's own DPI scale.
		TapAbsolute(World, Geometry.LocalToAbsolute(Pixel / FMath::Max(Geometry.Scale, KINDA_SMALL_NUMBER)));
	}

	/** Click the centre of the laid-out widget called Name in this world (the largest, if several). */
	static void TapWidget(UWorld* World, const FName Name)
	{
		const UWidget* Best = nullptr;
		double		   BestArea = 0.0;
		for (TObjectIterator<UWidget> It; It; ++It)
		{
			if (It->GetFName() != Name || It->GetWorld() != World || !It->GetCachedWidget().IsValid())
			{
				continue;
			}
			const FVector2D Size = It->GetCachedGeometry().GetAbsoluteSize();
			if (Size.X * Size.Y > BestArea)
			{
				BestArea = Size.X * Size.Y;
				Best = *It;
			}
		}
		if (!Best)
		{
			UE_LOG(LogRammsSettings, Warning, TEXT("ramms.UI.TapWidget: no laid-out widget called %s."), *Name.ToString());
			return;
		}
		const FVector2D Centre = Best->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
		UE_LOG(LogRammsSettings, Log, TEXT("ramms.UI.TapWidget: %s at (%.0f, %.0f)."), *Name.ToString(), Centre.X, Centre.Y);
		TapAbsolute(World, Centre);
	}

#endif // !UE_BUILD_SHIPPING

	static FAutoConsoleCommandWithWorldAndArgs OpenCommand(
		TEXT("ramms.Settings.Open"), TEXT("Open the RAMMS settings panel."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(World))
			{
				Settings->OpenSettings();
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs CloseCommand(
		TEXT("ramms.Settings.Close"), TEXT("Close the RAMMS settings panel."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(World))
			{
				Settings->CloseSettings();
			}
		}));

#if !UE_BUILD_SHIPPING
	static FAutoConsoleCommandWithWorldAndArgs TapWidgetCommand(
		TEXT("ramms.UI.TapWidget"), TEXT("ramms.UI.TapWidget Name: click the centre of the laid-out widget called Name, through Slate, as a mouse would."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (Args.Num() >= 1)
			{
				TapWidget(World, FName(*Args[0]));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs TapCommand(
		TEXT("ramms.UI.Tap"), TEXT("ramms.UI.Tap X Y: click the game viewport at pixel (X, Y), through Slate, as a mouse would."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (Args.Num() >= 2)
			{
				TapViewport(World, FVector2D(FCString::Atof(*Args[0]), FCString::Atof(*Args[1])));
			}
		}));
#endif // !UE_BUILD_SHIPPING
} // namespace RammsSettings

URammsSettingsSubsystem* URammsSettingsSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<URammsSettingsSubsystem>() : nullptr;
}

bool URammsSettingsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Game and PIE worlds only: an editor world has no viewport to put a panel on, and applying the
	// operator's interface size to the editor would resize the editor.
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)
		&& Super::ShouldCreateSubsystem(Outer);
}

void URammsSettingsSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	// Size at once, so the first frame is drawn at it.
	ApplyDisplay();
	// The rest once the level's Blueprints have started listening.
	InWorld.GetTimerManager().SetTimer(StartApplyTimer, FTimerDelegate::CreateUObject(this, &URammsSettingsSubsystem::ApplyAll),
		RammsSettings::StartApplyDelaySeconds, false);
}

void URammsSettingsSubsystem::Deinitialize()
{
	if (Panel)
	{
		Panel->RemoveFromParent();
		Panel = nullptr;
	}
	// The interface size lives on a global object. Put the project's own back when a world goes, so
	// leaving a PIE session does not leave the editor's widget previews and the next session at the
	// operator's size; a game world sets it again as it starts.
	if (RammsSettings::BaseApplicationScale.IsSet())
	{
		GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = RammsSettings::BaseApplicationScale.GetValue();
	}
	Super::Deinitialize();
}

APlayerController* URammsSettingsSubsystem::FindPlayerController() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetFirstPlayerController() : nullptr;
}

// ── The panel ───────────────────────────────────────────

void URammsSettingsSubsystem::OpenSettings()
{
	if (Panel && !Panel->IsInViewport())
	{
		// Taken off the viewport by something else (RemoveAllWidgets): start again.
		Panel = nullptr;
	}
	if (Panel)
	{
		// Open already, or closing still: take it back rather than stacking a second one on it.
		Panel->Reopen();
		return;
	}
	APlayerController* PC = FindPlayerController();
	if (!PC)
	{
		UE_LOG(LogRammsSettings, Warning, TEXT("No player controller to open the settings panel for."));
		return;
	}
	Panel = CreateWidget<URammsSettingsPanel>(PC, URammsSettingsPanel::StaticClass(), TEXT("RammsSettingsPanel"));
	if (!Panel)
	{
		return;
	}
	Panel->AddToViewport(PanelZOrder);
	Panel->Open();
}

void URammsSettingsSubsystem::CloseSettings()
{
	if (Panel)
	{
		Panel->Close();
	}
}

void URammsSettingsSubsystem::ToggleSettings()
{
	if (IsSettingsOpen())
	{
		CloseSettings();
	}
	else
	{
		OpenSettings();
	}
}

bool URammsSettingsSubsystem::IsSettingsOpen() const
{
	return Panel && Panel->IsInViewport() && !Panel->IsClosing();
}

void URammsSettingsSubsystem::NotifyPanelClosed(URammsSettingsPanel* ClosedPanel)
{
	if (Panel == ClosedPanel)
	{
		Panel = nullptr;
	}
}

// ── Changing a setting ──────────────────────────────────

void URammsSettingsSubsystem::SetProjectionMethod(ERammsProjectionMethod Method)
{
	URammsUserSettings::Get()->ProjectionMethod = Method;
	ApplyProjection();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, ProjectionMethod));
}

void URammsSettingsSubsystem::SetDetectionBoxHoldSeconds(float Seconds)
{
	URammsUserSettings::Get()->DetectionBoxHoldSeconds = Seconds < 0.0f ? -1.0f : Seconds;
	ApplyDetections();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, DetectionBoxHoldSeconds));
}

void URammsSettingsSubsystem::SetFadeAgingDetectionBoxes(bool bFade)
{
	URammsUserSettings::Get()->bFadeAgingDetectionBoxes = bFade;
	ApplyDetections();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bFadeAgingDetectionBoxes));
}

void URammsSettingsSubsystem::SetShowDetectionLabels(bool bShow)
{
	URammsUserSettings::Get()->bShowDetectionLabels = bShow;
	ApplyDetections();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowDetectionLabels));
}

void URammsSettingsSubsystem::SetInterfaceScale(float Scale)
{
	URammsUserSettings::Get()->InterfaceScale = FMath::Clamp(Scale, 0.6f, 2.0f);
	ApplyDisplay();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, InterfaceScale));
}

void URammsSettingsSubsystem::ResetToDefaults()
{
	URammsUserSettings::Get()->ResetToDefaults();
	ApplyAll();
	Changed(NAME_None);
}

void URammsSettingsSubsystem::Changed(FName SettingName)
{
	URammsUserSettings::Get()->Save();
	MirrorToPropertyStore();
	OnSettingsChanged.Broadcast(SettingName);
}

// ── Applying ────────────────────────────────────────────

void URammsSettingsSubsystem::ApplyAll()
{
	ApplyProjection();
	ApplyDetections();
	ApplyDisplay();
	MirrorToPropertyStore();
}

void URammsSettingsSubsystem::ApplyProjection()
{
	URammsUISubsystem* UI = GetWorld() ? GetWorld()->GetSubsystem<URammsUISubsystem>() : nullptr;
	if (!UI)
	{
		return;
	}
	const ERammsProjectionMethod Method = URammsUserSettings::Get()->ProjectionMethod;
	// The two turned off first, the one turned on last: each handler owns its own piece (PGM, the
	// plane mesh, the ellipsoid mesh), and switching the PGM off after a mesh came on would be fine
	// too, but this order never has two methods drawing at once even for a frame.
	const bool b3D = Method == ERammsProjectionMethod::Depth3D;
	const bool bPlane = Method == ERammsProjectionMethod::Plane;
	const bool bEllipsoid = Method == ERammsProjectionMethod::Ellipsoid;
	if (!b3D)
	{
		RammsSettings::BroadcastBool(UI, TEXT("3DProjectionEnabled"), false);
	}
	if (!bPlane)
	{
		RammsSettings::BroadcastBool(UI, TEXT("PlanarProjectionEnabled"), false);
	}
	if (!bEllipsoid)
	{
		RammsSettings::BroadcastBool(UI, TEXT("EllipsoidalProjectionEnabled"), false);
	}
	if (b3D)
	{
		RammsSettings::BroadcastBool(UI, TEXT("3DProjectionEnabled"), true);
	}
	if (bPlane)
	{
		RammsSettings::BroadcastBool(UI, TEXT("PlanarProjectionEnabled"), true);
	}
	if (bEllipsoid)
	{
		RammsSettings::BroadcastBool(UI, TEXT("EllipsoidalProjectionEnabled"), true);
	}
}

void URammsSettingsSubsystem::ApplyDetections()
{
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	const UWorld*			  World = GetWorld();
	for (TObjectIterator<URammsDetectionWorldMarkers> It; It; ++It)
	{
		if (It->GetWorld() == World && !It->IsTemplate())
		{
			It->SetHideUnseenAfterSeconds(Settings->DetectionBoxHoldSeconds);
			It->SetDimMarkersWhenStale(Settings->bFadeAgingDetectionBoxes);
		}
	}
	for (TObjectIterator<URammsDetectionWorldLabels> It; It; ++It)
	{
		if (It->GetWorld() == World && !It->IsTemplate())
		{
			It->SetVisibility(Settings->bShowDetectionLabels ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
}

void URammsSettingsSubsystem::ApplyDisplay()
{
	UUserInterfaceSettings* UISettings = GetMutableDefault<UUserInterfaceSettings>();
	if (!RammsSettings::BaseApplicationScale.IsSet())
	{
		RammsSettings::BaseApplicationScale = UISettings->ApplicationScale;
	}
	UISettings->ApplicationScale = RammsSettings::BaseApplicationScale.GetValue() * URammsUserSettings::Get()->InterfaceScale;
}

void URammsSettingsSubsystem::MirrorToPropertyStore()
{
	URammsUISubsystem* UI = GetWorld() ? GetWorld()->GetSubsystem<URammsUISubsystem>() : nullptr;
	if (!UI)
	{
		return;
	}
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	UI->SetPropertyAsByte(TEXT("Settings.ProjectionMethod"), static_cast<uint8>(Settings->ProjectionMethod));
	UI->SetPropertyAsFloat(TEXT("Settings.DetectionBoxHoldSeconds"), Settings->DetectionBoxHoldSeconds);
	UI->SetPropertyAsBool(TEXT("Settings.FadeAgingDetectionBoxes"), Settings->bFadeAgingDetectionBoxes);
	UI->SetPropertyAsBool(TEXT("Settings.ShowDetectionLabels"), Settings->bShowDetectionLabels);
	UI->SetPropertyAsFloat(TEXT("Settings.InterfaceScale"), Settings->InterfaceScale);
}
