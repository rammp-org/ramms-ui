// RammsSettingsSubsystem.cpp

#include "RammsSettingsSubsystem.h"

#include "Components/LightComponentBase.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "RammsCameraProjectionManager.h"
#include "RammsDepthSheet.h"
#include "RammsMapMesh.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsUIEventTypes.h"
#include "RammsUISubsystem.h"
#include "Containers/Ticker.h"
#include "TimerManager.h"
#include "Types/ReflectionMetadata.h"
#include "UI/RammsArmButtons.h"
#include "UI/RammsCameraPoseDebug.h"
#include "UI/RammsDetectionWorldLabels.h"
#include "UI/RammsSettingsPanel.h"
#include "UI/RammsViewControl.h"
#include "UI/RammsZoomControl.h"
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

	/** Worlds applying the operator's interface size now. The project's value is taken when the first
	 *  starts and put back when the last goes, so two PIE worlds do not undo each other. */
	static int32 ScaleWorlds = 0;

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

	static void BroadcastFloat(URammsUISubsystem* UI, FName EventName, float Value)
	{
		FRammsUIEvent Event;
		Event.EventName = EventName;
		Event.FloatValue = Value;
		UI->BroadcastCustomUIEvent(Event);
	}

	// The 3D depth events, as WBP_VisualizationControls sends them and BP_MobileDisplayActor handles them.
	static const FName PGMStretchEvent(TEXT("OnPGMStretchChanged"));
	static const FName PGMMinDepthEvent(TEXT("OnPGMMinDepthChanged"));
	static const FName PGMMaxDepthEvent(TEXT("OnPGMMaxDepthChanged"));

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

	/**
	 * Log what a touch or click at a point of the game viewport (its pixels) would hit: Slate's hit-test
	 * path there, leaf first, each widget with its type, its UMG name and asset (where Slate knows them),
	 * its visibility and its size. An event goes to the leaf and bubbles up the path until a widget
	 * handles it; the game viewport (SViewport) last, which is where a drag orbits the camera.
	 */
	static void LogWidgetsAt(UWorld* World, const FVector2D& Pixel)
	{
		TSharedPtr<SViewport> ViewportWidget = World && World->GetGameViewport() ? World->GetGameViewport()->GetGameViewportWidget() : nullptr;
		if (!ViewportWidget.IsValid() || !FSlateApplication::IsInitialized())
		{
			return;
		}
		const FGeometry&   Geometry = ViewportWidget->GetTickSpaceGeometry();
		const FVector2D	   Screen = Geometry.LocalToAbsolute(Pixel / FMath::Max(Geometry.Scale, KINDA_SMALL_NUMBER));
		FSlateApplication& Slate = FSlateApplication::Get();
		const FWidgetPath  Path = Slate.LocateWindowUnderMouse(Screen, Slate.GetInteractiveTopLevelWindows(), false, 0);
		UE_LOG(LogRammsSettings, Display, TEXT("ramms.UI.WidgetsAt %.0f %.0f: %d widgets, leaf first"), Pixel.X, Pixel.Y, Path.Widgets.Num());
		for (int32 Index = Path.Widgets.Num() - 1; Index >= 0; --Index)
		{
			const FArrangedWidget& Arranged = Path.Widgets[Index];
			const SWidget&		   Widget = Arranged.Widget.Get();
			const FVector2D		   Size = Arranged.Geometry.GetAbsoluteSize();
			UE_LOG(LogRammsSettings, Display, TEXT("  %s  %s  [%s]  %.0fx%.0f"), *Widget.GetTypeAsString(), *FReflectionMetaData::GetWidgetDebugInfo(&Widget),
				*Widget.GetVisibility().ToString(), Size.X, Size.Y);
		}
	}

	/** A game viewport pixel as an absolute (desktop) Slate position; false without a viewport. */
	static bool ViewportPixelToAbsolute(UWorld* World, const FVector2D& Pixel, FVector2D& OutScreen)
	{
		TSharedPtr<SViewport> ViewportWidget = World && World->GetGameViewport() ? World->GetGameViewport()->GetGameViewportWidget() : nullptr;
		if (!ViewportWidget.IsValid())
		{
			return false;
		}
		const FGeometry& Geometry = ViewportWidget->GetTickSpaceGeometry();
		OutScreen = Geometry.LocalToAbsolute(Pixel / FMath::Max(Geometry.Scale, KINDA_SMALL_NUMBER));
		return true;
	}

	/**
	 * Drag one finger from one viewport pixel to another over Seconds, through Slate's touch events
	 * (started, a move every frame, ended), as a touchscreen delivers them: for testing what a drag
	 * on the HUD reaches, such as the orbit camera behind it.
	 */
	static void TouchDrag(UWorld* World, const FVector2D& FromPixel, const FVector2D& ToPixel, float Seconds)
	{
		FVector2D From, To;
		if (!FSlateApplication::IsInitialized() || !ViewportPixelToAbsolute(World, FromPixel, From) || !ViewportPixelToAbsolute(World, ToPixel, To))
		{
			return;
		}
		TSharedPtr<SWindow> Window = World->GetGameViewport()->GetWindow();
		if (!Window.IsValid())
		{
			return;
		}
		constexpr uint32 Finger = 0;
		FSlateApplication::Get().ProcessTouchStartedEvent(Window->GetNativeWindow(), FPointerEvent(0, Finger, From, From, 1.0f, true));
		const double Start = FPlatformTime::Seconds();
		FVector2D	 Last = From;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([From, To, Seconds, Start, Last](float) mutable {
			if (!FSlateApplication::IsInitialized())
			{
				return false;
			}
			const double	Alpha = FMath::Clamp((FPlatformTime::Seconds() - Start) / FMath::Max(Seconds, 0.01f), 0.0, 1.0);
			const FVector2D At = FMath::Lerp(From, To, Alpha);
			FSlateApplication::Get().ProcessTouchMovedEvent(FPointerEvent(0, Finger, At, Last, 1.0f, true));
			Last = At;
			if (Alpha >= 1.0)
			{
				FSlateApplication::Get().ProcessTouchEndedEvent(FPointerEvent(0, Finger, At, At, 0.0f, true));
				return false;
			}
			return true;
		}));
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

	static FAutoConsoleCommandWithWorldAndArgs WidgetsAtCommand(
		TEXT("ramms.UI.WidgetsAt"), TEXT("ramms.UI.WidgetsAt X Y: log the widgets a touch at game viewport pixel (X, Y) would hit, leaf first."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (Args.Num() >= 2)
			{
				LogWidgetsAt(World, FVector2D(FCString::Atof(*Args[0]), FCString::Atof(*Args[1])));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs TouchDragCommand(
		TEXT("ramms.UI.TouchDrag"), TEXT("ramms.UI.TouchDrag X0 Y0 X1 Y1 [Seconds]: drag a finger across the game viewport (pixels), through Slate's touch events."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			if (Args.Num() >= 4)
			{
				TouchDrag(World, FVector2D(FCString::Atof(*Args[0]), FCString::Atof(*Args[1])), FVector2D(FCString::Atof(*Args[2]), FCString::Atof(*Args[3])),
					Args.Num() >= 5 ? FCString::Atof(*Args[4]) : 0.6f);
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

	URammsUserSettings* Settings = URammsUserSettings::Get();
	if (static_cast<uint8>(Settings->ProjectionMethod) > static_cast<uint8>(ERammsProjectionMethod::Splats))
	{
		// A hand-edited or future ini value: one of ours instead of nothing selected.
		Settings->ProjectionMethod = ERammsProjectionMethod::Depth3D;
	}
	if (Settings->DefaultsVersion < URammsUserSettings::CurrentDefaultsVersion)
	{
		// Saved under older defaults: those still at an old default take the new one (ApplyAll below
		// pushes them), and the version is written so this happens once.
		Settings->UpgradeDefaults();
		Settings->Save();
	}
	if (URammsUISubsystem* UI = InWorld.GetSubsystem<URammsUISubsystem>())
	{
		UI->OnCustomUIEvent.AddUniqueDynamic(this, &URammsSettingsSubsystem::HandleCustomUIEvent);
	}

	if (RammsSettings::ScaleWorlds++ == 0)
	{
		RammsSettings::BaseApplicationScale = GetDefault<UUserInterfaceSettings>()->ApplicationScale;
	}
	bHoldsScale = true;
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
	if (ZoomControl)
	{
		ZoomControl->RemoveFromParent();
		ZoomControl = nullptr;
	}
	if (ViewControl)
	{
		ViewControl->RemoveFromParent();
		ViewControl = nullptr;
	}
	if (ArmButtons)
	{
		ArmButtons->RemoveFromParent();
		ArmButtons = nullptr;
	}
	if (CameraPoseDebug)
	{
		CameraPoseDebug->RemoveFromParent();
		CameraPoseDebug = nullptr;
	}
	// The interface size lives on a global object. Put the project's own back when the last world
	// using it goes, so leaving a PIE session does not leave the editor's widget previews and the
	// next session at the operator's size, and forget it, so an edit to it between sessions counts.
	if (bHoldsScale)
	{
		bHoldsScale = false;
		if (--RammsSettings::ScaleWorlds == 0 && RammsSettings::BaseApplicationScale.IsSet())
		{
			GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = RammsSettings::BaseApplicationScale.GetValue();
			RammsSettings::BaseApplicationScale.Reset();
		}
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
	// No fixed name: a closed panel can still be alive (awaiting GC) under the same player
	// controller, and creating another of the same name would be built in place over it.
	Panel = CreateWidget<URammsSettingsPanel>(PC, URammsSettingsPanel::StaticClass());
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
	URammsUserSettings::Get()->bProjectionChosen = true;
	ApplyProjection();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, ProjectionMethod));
}

void URammsSettingsSubsystem::SetLegacyDepthView(bool bLegacy)
{
	URammsUserSettings::Get()->bLegacyDepthView = bLegacy;
	ApplyDepthViewStyle();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bLegacyDepthView));
}

void URammsSettingsSubsystem::ApplyDepthViewStyle()
{
	// Also before the operator has chosen a method: "3D depth" is the level's own, and it is drawn
	// as the operator's style.
	const ERammsProjectionMethod InUse = GetProjectionInUse();
	if (InUse == ERammsProjectionMethod::Depth3D || InUse == ERammsProjectionMethod::Splats)
	{
		SetDepthRenderStyle(URammsUserSettings::Get()->bLegacyDepthView ? ERammsDepthRenderStyle::Mesh : ERammsDepthRenderStyle::Splats);
	}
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

void URammsSettingsSubsystem::SetDepthSheetCameraImage(bool bShow)
{
	URammsUserSettings::Get()->bDepthSheetCameraImage = bShow;
	ApplyDetections();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bDepthSheetCameraImage));
}

void URammsSettingsSubsystem::SetShowMap(bool bShow)
{
	URammsUserSettings::Get()->bShowMap = bShow;
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowMap));
}

void URammsSettingsSubsystem::SetMapTwoSided(bool bTwoSided)
{
	URammsUserSettings::Get()->bMapTwoSided = bTwoSided;
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bMapTwoSided));
}

void URammsSettingsSubsystem::SetMapStyle(ERammsMapStyle Style)
{
	URammsUserSettings::Get()->MapStyle = Style;
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, MapStyle));
}

void URammsSettingsSubsystem::SetMapColourAmount(float Amount)
{
	URammsUserSettings::Get()->MapColourAmount = FMath::Clamp(Amount, 0.0f, 1.0f);
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, MapColourAmount));
}

void URammsSettingsSubsystem::SetMapFlatHue(float Hue)
{
	URammsUserSettings::Get()->MapFlatHue = Hue < 0.0f ? -1.0f : FMath::Fmod(Hue, 360.0f);
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, MapFlatHue));
}

void URammsSettingsSubsystem::SetMapFlatOpacity(float Opacity)
{
	URammsUserSettings::Get()->MapFlatOpacity = FMath::Clamp(Opacity, 0.1f, 1.0f);
	ApplyMap();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, MapFlatOpacity));
}

void URammsSettingsSubsystem::SetDarkBackground(bool bDark)
{
	URammsUserSettings::Get()->bDarkBackground = bDark;
	ApplyBackground();
	ApplyMap(); // the map's styles are tuned to the background
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bDarkBackground));
}

const FName URammsSettingsSubsystem::BackgroundTag(TEXT("RammsBackground"));

namespace RammsSettings
{
	/** A sky atmosphere, atmospheric fog, height fog or volumetric cloud: by class name, so a class an
	 *  engine version drops (AtmosphericFog) costs nothing. */
	static bool IsSkyComponent(const UActorComponent& Component)
	{
		const FString Name = Component.GetClass()->GetName();
		return Name.Contains(TEXT("SkyAtmosphere")) || Name.Contains(TEXT("AtmosphericFog")) || Name.Contains(TEXT("HeightFog"))
			|| Name.Contains(TEXT("VolumetricCloud"));
	}

	/** A backdrop: tagged RammsBackground, or a sky sphere (the engine's BP_Sky_Sphere). All it draws goes. */
	static bool IsBackdrop(const AActor& Actor)
	{
		if (Actor.ActorHasTag(URammsSettingsSubsystem::BackgroundTag))
		{
			return true;
		}
		const FString ClassName = Actor.GetClass()->GetName();
		return ClassName.Contains(TEXT("SkySphere")) || ClassName.Contains(TEXT("Sky_Sphere"));
	}
} // namespace RammsSettings

void URammsSettingsSubsystem::ApplyBackground()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (URammsUserSettings::Get()->bDarkBackground)
	{
		// Nothing drawn behind the scene is black: with the sky gone, so is the background. Components,
		// not actors, are hidden, and never a light: an actor holding the sun with its sky (a "sun and
		// sky" Blueprint) keeps the sun, and a static sky light keeps what it captured, so the chair and
		// the map are lit as before.
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			const bool bBackdrop = RammsSettings::IsBackdrop(**It);
			It->ForEachComponent(false, [this, bBackdrop](UActorComponent* Component) {
				USceneComponent* Scene = Cast<USceneComponent>(Component);
				const bool		 bHide = Scene && Scene->IsVisible() && !Scene->IsA<ULightComponentBase>()
					&& ((bBackdrop && Scene->IsA<UPrimitiveComponent>()) || RammsSettings::IsSkyComponent(*Scene));
				if (bHide)
				{
					Scene->SetVisibility(false);
					HiddenBackground.AddUnique(Scene);
				}
			});
		}
	}
	else
	{
		// Only what the dark background hid: anything the level hides stays hidden.
		for (const TWeakObjectPtr<USceneComponent>& Component : HiddenBackground)
		{
			if (Component.IsValid())
			{
				Component->SetVisibility(true);
			}
		}
		HiddenBackground.Reset();
	}
}

void URammsSettingsSubsystem::SetInterfaceScale(float Scale)
{
	URammsUserSettings::Get()->InterfaceScale = FMath::Clamp(Scale, 0.6f, 2.0f);
	ApplyDisplay();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, InterfaceScale));
}

void URammsSettingsSubsystem::SetPGMMaxEdgeStretch(float CM)
{
	URammsUserSettings::Get()->PGMMaxEdgeStretchCM = FMath::Max(0.0f, CM);
	ApplyPGM();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxEdgeStretchCM));
}

void URammsSettingsSubsystem::SetPGMMinDepth(float CM)
{
	URammsUserSettings::Get()->PGMMinDepthCM = FMath::Max(0.0f, CM);
	ApplyPGM();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMinDepthCM));
}

void URammsSettingsSubsystem::SetPGMMaxDepth(float CM)
{
	URammsUserSettings::Get()->PGMMaxDepthCM = FMath::Max(1.0f, CM);
	ApplyPGM();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxDepthCM));
}

void URammsSettingsSubsystem::SetPGMDecimation(int32 Decimation)
{
	URammsUserSettings::Get()->PGMDecimation = FMath::Clamp(Decimation, 1, 4);
	ApplyDepthView();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMDecimation));
}

void URammsSettingsSubsystem::SetDepthViewLighting(bool bEnable)
{
	URammsUserSettings::Get()->bDepthViewLighting = bEnable;
	ApplyDepthView();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bDepthViewLighting));
}

void URammsSettingsSubsystem::SetPointSize(float CM)
{
	URammsUserSettings::Get()->PointSizeCM = FMath::Max(0.1f, CM);
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointSizeCM));
}

void URammsSettingsSubsystem::SetPointDecimation(int32 Decimation)
{
	URammsUserSettings::Get()->PointDecimation = FMath::Clamp(Decimation, 1, 4);
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointDecimation));
}

void URammsSettingsSubsystem::SetPointColorMode(ERammsPointColorMode Mode)
{
	URammsUserSettings::Get()->PointColorMode = Mode;
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointColorMode));
}

void URammsSettingsSubsystem::SetRoundPoints(bool bRound)
{
	URammsUserSettings::Get()->bRoundPoints = bRound;
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bRoundPoints));
}

void URammsSettingsSubsystem::SetPointFadeStart(float CM)
{
	// Negative: no fading.
	URammsUserSettings::Get()->PointFadeStartCM = CM < 0.0f ? -1.0f : FMath::Max(1.0f, CM);
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointFadeStartCM));
}

void URammsSettingsSubsystem::SetPointFadeLength(float CM)
{
	URammsUserSettings::Get()->PointFadeLengthCM = FMath::Max(1.0f, CM);
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointFadeLengthCM));
}

void URammsSettingsSubsystem::SetPointSizeDistanceScale(float Scale)
{
	URammsUserSettings::Get()->PointSizeDistanceScale = FMath::Max(0.0f, Scale);
	ApplyPointCloud();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PointSizeDistanceScale));
}

void URammsSettingsSubsystem::SetShowViewButton(bool bShow)
{
	URammsUserSettings::Get()->bShowViewButton = bShow;
	ApplyViewButton();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowViewButton));
}

void URammsSettingsSubsystem::SetShowArmControls(bool bShow)
{
	URammsUserSettings::Get()->bShowArmControls = bShow;
	ApplyArmControls();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowArmControls));
}

void URammsSettingsSubsystem::SetShowCameraPoses(bool bShow)
{
	URammsUserSettings::Get()->bShowCameraPoses = bShow;
	ApplyCameraPoses();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowCameraPoses));
}

void URammsSettingsSubsystem::SetShowZoomButton(bool bShow)
{
	URammsUserSettings::Get()->bShowZoomButton = bShow;
	ApplyZoom();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowZoomButton));
}

void URammsSettingsSubsystem::SetDoubleTapDragZoom(bool bEnable)
{
	// Nothing to push: URammsWorldTapLayer reads it as each press arrives.
	URammsUserSettings::Get()->bDoubleTapDragZoom = bEnable;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bDoubleTapDragZoom));
}

void URammsSettingsSubsystem::SetTapOffToDeselect(bool bEnable)
{
	// Nothing to push: URammsWorldTapLayer reads it as each tap lands.
	URammsUserSettings::Get()->bTapOffToDeselect = bEnable;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bTapOffToDeselect));
}

void URammsSettingsSubsystem::SetOrbitPointAhead(float CM)
{
	// Nothing to push: the project's orbit camera reads it each frame and eases to it.
	URammsUserSettings::Get()->OrbitPointAheadCM = FMath::Clamp(CM, -500.0f, 500.0f);
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, OrbitPointAheadCM));
}

void URammsSettingsSubsystem::SetTurntable(bool bOn)
{
	// Nothing to push: the project's orbit camera reads it each frame.
	URammsUserSettings::Get()->bTurntable = bOn;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bTurntable));
}

void URammsSettingsSubsystem::SetTurntableSpeed(float DegreesPerSecond)
{
	URammsUserSettings::Get()->TurntableDegreesPerSecond = FMath::Clamp(DegreesPerSecond, 0.05f, 90.0f);
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, TurntableDegreesPerSecond));
}

const FName URammsSettingsSubsystem::ProjectionPlaneTag(TEXT("RammsProjectionPlane"));

void URammsSettingsSubsystem::SetPlaneSize(float CM)
{
	URammsUserSettings::Get()->PlaneSizeCM = FMath::Clamp(CM, 100.0f, 10000.0f);
	ApplyPlaneSize();
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PlaneSizeCM));
}

void URammsSettingsSubsystem::ApplyPlaneSize()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const float Size = URammsUserSettings::Get()->PlaneSizeCM;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		UStaticMeshComponent* Plane = *It;
		if (!IsValid(Plane) || Plane->GetWorld() != World || !Plane->ComponentHasTag(ProjectionPlaneTag) || !Plane->GetStaticMesh())
		{
			continue;
		}
		// Its mesh's own width (the engine plane is 100 cm) and the parent's scale: Size world cm wide.
		const FVector MeshSize = Plane->GetStaticMesh()->GetBoundingBox().GetSize();
		const FVector Parent = Plane->GetAttachParent() ? Plane->GetAttachParent()->GetComponentScale().GetAbs() : FVector::OneVector;
		if (MeshSize.X < KINDA_SMALL_NUMBER || MeshSize.Y < KINDA_SMALL_NUMBER || Parent.X < KINDA_SMALL_NUMBER || Parent.Y < KINDA_SMALL_NUMBER)
		{
			continue;
		}
		FVector Scale = Plane->GetRelativeScale3D();
		Scale.X = Size / (MeshSize.X * Parent.X);
		Scale.Y = Size / (MeshSize.Y * Parent.Y);
		Plane->SetRelativeScale3D(Scale);
	}
}

void URammsSettingsSubsystem::SetEllipsoidTopHeight(float CM)
{
	// Nothing to push: URammsProjectionDomeComponent reads it each frame.
	URammsUserSettings::Get()->EllipsoidTopHeightCM = FMath::Clamp(CM, 0.0f, 1000.0f);
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, EllipsoidTopHeightCM));
}

void URammsSettingsSubsystem::SetCameraOverlayFit(ERammsCameraOverlayFit Fit)
{
	// Nothing to push: URammsCameraOverlayPortal reads it as it lays out its frame.
	URammsUserSettings::Get()->CameraOverlayFit = Fit;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, CameraOverlayFit));
}

void URammsSettingsSubsystem::SetDetectionBoxStyle(ERammsEffectStyle Style)
{
	// Nothing to push: every ARammsDetectionWorldMarker reads it as it draws.
	URammsUserSettings::Get()->DetectionBoxStyle = Style;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, DetectionBoxStyle));
}

void URammsSettingsSubsystem::SetZoneStyle(ERammsEffectStyle Style)
{
	// Nothing to push: ARammsGuidanceZones reads it as it draws.
	URammsUserSettings::Get()->ZoneStyle = Style;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, ZoneStyle));
}

void URammsSettingsSubsystem::SetRobotControlsCameraOverlay(bool bEnable)
{
	// Nothing to push: URammsCameraOverlayLibrary reads it as each tap outside the overlay lands.
	URammsUserSettings::Get()->bRobotControlsCameraOverlay = bEnable;
	Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bRobotControlsCameraOverlay));
}

void URammsSettingsSubsystem::ResetToDefaults()
{
	URammsUserSettings::Get()->ResetToDefaults();
	// Every setting counts as changed: back at its default, it still has to be put back on the
	// objects the old values were pushed onto.
	for (TFieldIterator<FProperty> It(URammsUserSettings::StaticClass()); It; ++It)
	{
		Touched.Add(It->GetFName());
	}
	// Reset is an explicit ask, so the projection goes back to 3D depth (what Map_UI starts with)
	// even though no method counts as chosen any more.
	ApplyPointCloud();
	ApplyDepthView();
	ApplyProjection(true);
	ApplyPGM();
	ApplyDetections();
	ApplyMap();
	ApplyDisplay();
	ApplyBackground();
	ApplyZoom();
	ApplyViewButton();
	ApplyArmControls();
	ApplyCameraPoses();
	ApplyPlaneSize();
	Changed(NAME_None);
}

void URammsSettingsSubsystem::Changed(FName SettingName)
{
	if (!SettingName.IsNone())
	{
		Touched.Add(SettingName);
	}
	URammsUserSettings::Get()->Save();
	MirrorToPropertyStore();
	OnSettingsChanged.Broadcast(SettingName);
}

// ── Applying ────────────────────────────────────────────

void URammsSettingsSubsystem::ApplyAll()
{
	ApplyPointCloud();
	ApplyDepthView();
	ApplyProjection();
	ApplyDepthViewStyle();
	ApplyPGM();
	ApplyDetections();
	ApplyMap();
	ApplyDisplay();
	ApplyBackground();
	ApplyZoom();
	ApplyViewButton();
	ApplyArmControls();
	ApplyCameraPoses();
	ApplyPlaneSize();
	MirrorToPropertyStore();
}

ERammsProjectionMethod URammsSettingsSubsystem::GetProjectionInUse() const
{
	if (ProjectionInUse.IsSet())
	{
		return ProjectionInUse.GetValue();
	}
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	return Settings->bProjectionChosen ? Settings->ProjectionMethod : ERammsProjectionMethod::Depth3D;
}

void URammsSettingsSubsystem::HandleCustomUIEvent(const FRammsUIEvent& Event)
{
	// A 3D depth limit set by something else (WBP_VisualizationControls, the robot's side), or ours
	// coming back: an operator who set that limit keeps the one now in use, as for the method below.
	{
		URammsUserSettings* Settings = URammsUserSettings::Get();
		float*				Stored = nullptr;
		FName				Name;
		if (Event.EventName == RammsSettings::PGMStretchEvent)
		{
			Stored = &Settings->PGMMaxEdgeStretchCM;
			Name = GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxEdgeStretchCM);
		}
		else if (Event.EventName == RammsSettings::PGMMinDepthEvent)
		{
			Stored = &Settings->PGMMinDepthCM;
			Name = GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMinDepthCM);
		}
		else if (Event.EventName == RammsSettings::PGMMaxDepthEvent)
		{
			Stored = &Settings->PGMMaxDepthCM;
			Name = GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxDepthCM);
		}
		if (Stored)
		{
			if (*Stored >= 0.0f && !FMath::IsNearlyEqual(*Stored, Event.FloatValue))
			{
				*Stored = Event.FloatValue;
				Changed(Name);
			}
			else
			{
				OnSettingsChanged.Broadcast(Name);
			}
			return;
		}
	}

	// Only a method being switched ON says which one is in use; the offs come with every switch.
	if (!Event.bEnabled)
	{
		return;
	}
	TOptional<ERammsProjectionMethod> Method;
	if (Event.EventName == TEXT("3DProjectionEnabled"))
	{
		const ERammsDepthRenderStyle Drawn = GetDrawnDepthStyle();
		Method = Drawn == ERammsDepthRenderStyle::Points ? ERammsProjectionMethod::PointCloud : ERammsProjectionMethod::Depth3D;
	}
	else if (Event.EventName == TEXT("PlanarProjectionEnabled"))
	{
		Method = ERammsProjectionMethod::Plane;
	}
	else if (Event.EventName == TEXT("EllipsoidalProjectionEnabled"))
	{
		Method = ERammsProjectionMethod::Ellipsoid;
	}
	if (!Method.IsSet() || ProjectionInUse == Method)
	{
		return;
	}
	ProjectionInUse = Method;
	// Switched by something else (another control, the robot's side): an operator who chose a method
	// keeps the one now in use, rather than having the panel and the next start put the old one back.
	URammsUserSettings* Settings = URammsUserSettings::Get();
	if (Settings->bProjectionChosen && Settings->ProjectionMethod != Method.GetValue())
	{
		Settings->ProjectionMethod = Method.GetValue();
		Changed(GET_MEMBER_NAME_CHECKED(URammsUserSettings, ProjectionMethod));
	}
	else
	{
		OnSettingsChanged.Broadcast(GET_MEMBER_NAME_CHECKED(URammsUserSettings, ProjectionMethod));
	}
}

void URammsSettingsSubsystem::ApplyProjection(bool bForce)
{
	URammsUISubsystem* UI = GetWorld() ? GetWorld()->GetSubsystem<URammsUISubsystem>() : nullptr;
	if (!UI || !(bForce || URammsUserSettings::Get()->bProjectionChosen))
	{
		return;
	}
	const ERammsProjectionMethod Method = URammsUserSettings::Get()->ProjectionMethod;
	// The two turned off first, the one turned on last: each handler owns its own piece (PGM, the
	// plane mesh, the ellipsoid mesh), and switching the PGM off after a mesh came on would be fine
	// too, but this order never has two methods drawing at once even for a frame.
	// The point cloud is the 3D depth view drawn as points: the same event switches it on, with the
	// projection managers told first which way to draw it.
	const bool bPoints = Method == ERammsProjectionMethod::PointCloud;
	const bool bSplats = Method == ERammsProjectionMethod::Splats;
	const bool b3D = Method == ERammsProjectionMethod::Depth3D || bPoints || bSplats;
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
		const bool bLegacy = URammsUserSettings::Get()->bLegacyDepthView;
		SetDepthRenderStyle(bPoints ? ERammsDepthRenderStyle::Points : (bSplats || !bLegacy ? ERammsDepthRenderStyle::Splats : ERammsDepthRenderStyle::Mesh));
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

URammsCameraProjectionManager* URammsSettingsSubsystem::FindProjectionManager() const
{
	const UWorld*				   World = GetWorld();
	URammsCameraProjectionManager* Found = nullptr;
	for (TObjectIterator<URammsCameraProjectionManager> It; It; ++It)
	{
		if (It->GetWorld() != World || It->IsTemplate())
		{
			continue;
		}
		if (It->bEnablePGM)
		{
			return *It;
		}
		if (!Found)
		{
			Found = *It;
		}
	}
	return Found;
}

void URammsSettingsSubsystem::GetPGMInUse(float& MaxEdgeStretchCM, float& MinDepthCM, float& MaxDepthCM) const
{
	const URammsUserSettings*			 Settings = URammsUserSettings::Get();
	const URammsCameraProjectionManager* Manager = FindProjectionManager();
	const URammsCameraProjectionManager* Defaults = GetDefault<URammsCameraProjectionManager>();
	const URammsCameraProjectionManager* Scene = Manager ? Manager : Defaults;
	// The stored value where there is one, not the manager's: the manager takes a pushed value in an
	// event handler that may run after whoever is asking.
	MaxEdgeStretchCM = Settings->PGMMaxEdgeStretchCM >= 0.0f ? Settings->PGMMaxEdgeStretchCM : Scene->MaxEdgeStretchCM;
	MinDepthCM = Settings->PGMMinDepthCM >= 0.0f ? Settings->PGMMinDepthCM : Scene->MinDepthCM;
	MaxDepthCM = Settings->PGMMaxDepthCM >= 0.0f ? Settings->PGMMaxDepthCM : Scene->MaxDepthCM;
}

void URammsSettingsSubsystem::ApplyPGM()
{
	URammsUISubsystem* UI = GetWorld() ? GetWorld()->GetSubsystem<URammsUISubsystem>() : nullptr;
	if (!UI)
	{
		return;
	}
	// The scene's own values, before anything of ours reaches it: what a reset goes back to.
	if (!PGMBaseline.IsSet())
	{
		if (const URammsCameraProjectionManager* Manager = FindProjectionManager())
		{
			PGMBaseline = FVector3f(Manager->MaxEdgeStretchCM, Manager->MinDepthCM, Manager->MaxDepthCM);
		}
	}
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	auto Push = [&](FName Setting, float Value, float Baseline, FName EventName) {
		if (Value >= 0.0f)
		{
			RammsSettings::BroadcastFloat(UI, EventName, Value);
		}
		else if (Touched.Contains(Setting) && PGMBaseline.IsSet())
		{
			// Back to unset this session (a reset): the scene's own value again.
			RammsSettings::BroadcastFloat(UI, EventName, Baseline);
		}
	};
	const FVector3f Base = PGMBaseline.Get(FVector3f::ZeroVector);
	Push(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxEdgeStretchCM), Settings->PGMMaxEdgeStretchCM, Base.X, RammsSettings::PGMStretchEvent);
	Push(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMinDepthCM), Settings->PGMMinDepthCM, Base.Y, RammsSettings::PGMMinDepthEvent);
	Push(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMMaxDepthCM), Settings->PGMMaxDepthCM, Base.Z, RammsSettings::PGMMaxDepthEvent);
}

int32 URammsSettingsSubsystem::GetPGMDecimationInUse() const
{
	const int32 Stored = URammsUserSettings::Get()->PGMDecimation;
	if (Stored >= 1)
	{
		return Stored;
	}
	const URammsCameraProjectionManager* Manager = FindProjectionManager();
	return (Manager ? Manager : GetDefault<URammsCameraProjectionManager>())->Decimation;
}

void URammsSettingsSubsystem::ApplyDepthView()
{
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	const UWorld*			  World = GetWorld();
	if (!PGMDecimationBaseline.IsSet())
	{
		if (const URammsCameraProjectionManager* Manager = FindProjectionManager())
		{
			PGMDecimationBaseline = Manager->Decimation;
		}
	}
	// The operator's detail if set; after a reset this session, the scene's own back; else untouched.
	int32 Decimation = 0;
	if (Settings->PGMDecimation >= 1)
	{
		Decimation = FMath::Clamp(Settings->PGMDecimation, 1, 4);
	}
	else if (Touched.Contains(GET_MEMBER_NAME_CHECKED(URammsUserSettings, PGMDecimation)) && PGMDecimationBaseline.IsSet())
	{
		Decimation = PGMDecimationBaseline.GetValue();
	}
	for (TObjectIterator<URammsCameraProjectionManager> It; It; ++It)
	{
		if (It->GetWorld() != World || It->IsTemplate())
		{
			continue;
		}
		if (Decimation >= 1 && It->Decimation != Decimation)
		{
			It->SetDecimation(Decimation);
		}
		if (It->bDepthViewLighting != Settings->bDepthViewLighting)
		{
			It->SetDepthViewLighting(Settings->bDepthViewLighting);
		}
	}
}

void URammsSettingsSubsystem::ApplyPointCloud()
{
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	const UWorld*			  World = GetWorld();
	for (TObjectIterator<URammsCameraProjectionManager> It; It; ++It)
	{
		if (It->GetWorld() != World || It->IsTemplate())
		{
			continue;
		}
		FRammsPointCloudStyle Style = It->PointCloud;
		Style.SizeCM = Settings->PointSizeCM;
		Style.Decimation = FMath::Clamp(Settings->PointDecimation, 1, 4);
		Style.ColorMode = Settings->PointColorMode;
		Style.bRound = Settings->bRoundPoints;
		const bool bFade = Settings->PointFadeStartCM > 0.0f;
		Style.FadeStartCM = bFade ? Settings->PointFadeStartCM : 0.0f;
		Style.FadeEndCM = bFade ? Settings->PointFadeStartCM + FMath::Max(1.0f, Settings->PointFadeLengthCM) : 0.0f;
		Style.DistanceScale = FMath::Max(0.0f, Settings->PointSizeDistanceScale);
		It->SetPointCloudStyle(Style);
	}
}

void URammsSettingsSubsystem::SetDepthRenderStyle(ERammsDepthRenderStyle Style)
{
	const UWorld* World = GetWorld();
	for (TObjectIterator<URammsCameraProjectionManager> It; It; ++It)
	{
		if (It->GetWorld() == World && !It->IsTemplate() && It->DepthRenderStyle != Style)
		{
			It->SetDepthRenderStyle(Style);
		}
	}
}

ERammsDepthRenderStyle URammsSettingsSubsystem::GetDrawnDepthStyle() const
{
	const URammsCameraProjectionManager* Manager = FindProjectionManager();
	return Manager ? Manager->DepthRenderStyle : ERammsDepthRenderStyle::Mesh;
}

void URammsSettingsSubsystem::ApplyZoom()
{
	if (ZoomControl && !ZoomControl->IsInViewport())
	{
		// Taken off the viewport by something else (RemoveAllWidgets).
		ZoomControl = nullptr;
	}
	const bool bWanted = URammsUserSettings::Get()->bShowZoomButton;
	if (!bWanted)
	{
		if (ZoomControl)
		{
			ZoomControl->RemoveFromParent();
			ZoomControl = nullptr;
		}
		return;
	}
	if (ZoomControl)
	{
		return;
	}
	APlayerController* PC = FindPlayerController();
	if (!PC)
	{
		return;
	}
	ZoomControl = CreateWidget<URammsZoomControl>(PC, URammsZoomControl::StaticClass());
	if (ZoomControl)
	{
		ZoomControl->AddToViewport(ZoomControlZOrder);
	}
}

void URammsSettingsSubsystem::ApplyViewButton()
{
	if (ViewControl && !ViewControl->IsInViewport())
	{
		// Taken off the viewport by something else (RemoveAllWidgets).
		ViewControl = nullptr;
	}
	if (!URammsUserSettings::Get()->bShowViewButton)
	{
		if (ViewControl)
		{
			ViewControl->RemoveFromParent();
			ViewControl = nullptr;
		}
		return;
	}
	if (ViewControl)
	{
		return;
	}
	APlayerController* PC = FindPlayerController();
	if (!PC)
	{
		return;
	}
	ViewControl = CreateWidget<URammsViewControl>(PC, URammsViewControl::StaticClass());
	if (ViewControl)
	{
		ViewControl->AddToViewport(ViewControlZOrder);
	}
}

void URammsSettingsSubsystem::ApplyArmControls()
{
	if (ArmButtons && !ArmButtons->IsInViewport())
	{
		// Taken off the viewport by something else (RemoveAllWidgets).
		ArmButtons = nullptr;
	}
	if (!URammsUserSettings::Get()->bShowArmControls)
	{
		if (ArmButtons)
		{
			ArmButtons->RemoveFromParent();
			ArmButtons = nullptr;
		}
		return;
	}
	if (ArmButtons)
	{
		return;
	}
	APlayerController* PC = FindPlayerController();
	if (!PC)
	{
		return;
	}
	ArmButtons = CreateWidget<URammsArmButtons>(PC, URammsArmButtons::StaticClass());
	if (ArmButtons)
	{
		ArmButtons->AddToViewport(ArmButtonsZOrder);
	}
}

void URammsSettingsSubsystem::ApplyCameraPoses()
{
	if (CameraPoseDebug && !CameraPoseDebug->IsInViewport())
	{
		// Taken off the viewport by something else (RemoveAllWidgets).
		CameraPoseDebug = nullptr;
	}
	if (!URammsUserSettings::Get()->bShowCameraPoses)
	{
		if (CameraPoseDebug)
		{
			CameraPoseDebug->RemoveFromParent();
			CameraPoseDebug = nullptr;
		}
		return;
	}
	if (CameraPoseDebug)
	{
		return;
	}
	APlayerController* PC = FindPlayerController();
	if (!PC)
	{
		return;
	}
	CameraPoseDebug = CreateWidget<URammsCameraPoseDebug>(PC, URammsCameraPoseDebug::StaticClass());
	if (CameraPoseDebug)
	{
		CameraPoseDebug->AddToViewport(CameraPoseDebugZOrder);
	}
}

bool URammsSettingsSubsystem::ShouldPush(FName SettingName, bool bIsDefault) const
{
	return !bIsDefault || Touched.Contains(SettingName);
}

void URammsSettingsSubsystem::ApplyTo(URammsDetectionWorldMarkers* Markers) const
{
	if (!Markers)
	{
		return;
	}
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	if (ShouldPush(GET_MEMBER_NAME_CHECKED(URammsUserSettings, DetectionBoxHoldSeconds), Settings->DetectionBoxHoldSeconds < 0.0f))
	{
		Markers->SetHideUnseenAfterSeconds(Settings->DetectionBoxHoldSeconds);
	}
	if (ShouldPush(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bFadeAgingDetectionBoxes), Settings->bFadeAgingDetectionBoxes))
	{
		Markers->SetDimMarkersWhenStale(Settings->bFadeAgingDetectionBoxes);
	}
}

void URammsSettingsSubsystem::ApplyTo(URammsDetectionWorldLabels* Labels) const
{
	if (!Labels)
	{
		return;
	}
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	if (ShouldPush(GET_MEMBER_NAME_CHECKED(URammsUserSettings, bShowDetectionLabels), Settings->bShowDetectionLabels))
	{
		Labels->SetVisibility(Settings->bShowDetectionLabels ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void URammsSettingsSubsystem::ApplyTo(ARammsDepthSheet* Sheet) const
{
	if (!Sheet)
	{
		return;
	}
	// Always, not only once changed: the menu switch is the one place this is set, so a sheet placed in a
	// level with its own Show Camera Image setting follows the menu too.
	Sheet->SetShowCameraImage(URammsUserSettings::Get()->bDepthSheetCameraImage);
}

void URammsSettingsSubsystem::ApplyTo(ARammsMapMesh* Map) const
{
	if (!Map)
	{
		return;
	}
	// Always, as for the depth sheet: the menu is the one place these are set, and the map is spawned
	// by the stream receiver, not placed with values of its own.
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	Map->SetShowMap(Settings->bShowMap);
	Map->SetTwoSided(Settings->bMapTwoSided);
	Map->SetMapStyle(Settings->MapStyle, Settings->MapColourAmount, Settings->MapFlatHue, Settings->MapFlatOpacity, Settings->bDarkBackground);
}

void URammsSettingsSubsystem::ApplyMap()
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ARammsMapMesh> It(World); It; ++It)
		{
			ApplyTo(*It);
		}
	}
}

void URammsSettingsSubsystem::ApplyDetections()
{
	const UWorld* World = GetWorld();
	// The depth sheets too: the 3D scene built from depth, which the detections sit in.
	if (UWorld* SheetWorld = GetWorld())
	{
		for (TActorIterator<ARammsDepthSheet> It(SheetWorld); It; ++It)
		{
			ApplyTo(*It);
		}
	}
	for (TObjectIterator<URammsDetectionWorldMarkers> It; It; ++It)
	{
		if (It->GetWorld() == World && !It->IsTemplate())
		{
			ApplyTo(*It);
		}
	}
	for (TObjectIterator<URammsDetectionWorldLabels> It; It; ++It)
	{
		if (It->GetWorld() == World && !It->IsTemplate())
		{
			ApplyTo(*It);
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
	// Always set, default or not: it is a multiplier on the project's own value, so at 1 it is the
	// project's value, and nothing else in the HUD owns it.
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
	UI->SetPropertyAsBool(TEXT("Settings.DepthSheetCameraImage"), Settings->bDepthSheetCameraImage);
	UI->SetPropertyAsBool(TEXT("Settings.ShowMap"), Settings->bShowMap);
	UI->SetPropertyAsBool(TEXT("Settings.MapTwoSided"), Settings->bMapTwoSided);
	UI->SetPropertyAsFloat(TEXT("Settings.InterfaceScale"), Settings->InterfaceScale);
	UI->SetPropertyAsBool(TEXT("Settings.DarkBackground"), Settings->bDarkBackground);
	UI->SetPropertyAsFloat(TEXT("Settings.PGMMaxEdgeStretchCM"), Settings->PGMMaxEdgeStretchCM);
	UI->SetPropertyAsFloat(TEXT("Settings.PGMMinDepthCM"), Settings->PGMMinDepthCM);
	UI->SetPropertyAsFloat(TEXT("Settings.PGMMaxDepthCM"), Settings->PGMMaxDepthCM);
	UI->SetPropertyAsInt(TEXT("Settings.PGMDecimation"), Settings->PGMDecimation);
	UI->SetPropertyAsBool(TEXT("Settings.DepthViewLighting"), Settings->bDepthViewLighting);
	UI->SetPropertyAsFloat(TEXT("Settings.PointSizeCM"), Settings->PointSizeCM);
	UI->SetPropertyAsInt(TEXT("Settings.PointDecimation"), Settings->PointDecimation);
	UI->SetPropertyAsByte(TEXT("Settings.PointColorMode"), static_cast<uint8>(Settings->PointColorMode));
	UI->SetPropertyAsBool(TEXT("Settings.RoundPoints"), Settings->bRoundPoints);
	UI->SetPropertyAsFloat(TEXT("Settings.PointFadeStartCM"), Settings->PointFadeStartCM);
	UI->SetPropertyAsFloat(TEXT("Settings.PointFadeLengthCM"), Settings->PointFadeLengthCM);
	UI->SetPropertyAsFloat(TEXT("Settings.PointSizeDistanceScale"), Settings->PointSizeDistanceScale);
	UI->SetPropertyAsFloat(TEXT("Settings.OrbitPointAheadCM"), Settings->OrbitPointAheadCM);
	UI->SetPropertyAsBool(TEXT("Settings.Turntable"), Settings->bTurntable);
	UI->SetPropertyAsFloat(TEXT("Settings.TurntableDegreesPerSecond"), Settings->TurntableDegreesPerSecond);
	UI->SetPropertyAsFloat(TEXT("Settings.EllipsoidTopHeightCM"), Settings->EllipsoidTopHeightCM);
	UI->SetPropertyAsFloat(TEXT("Settings.PlaneSizeCM"), Settings->PlaneSizeCM);
	UI->SetPropertyAsBool(TEXT("Settings.ShowZoomButton"), Settings->bShowZoomButton);
	UI->SetPropertyAsBool(TEXT("Settings.ShowViewButton"), Settings->bShowViewButton);
	UI->SetPropertyAsBool(TEXT("Settings.ShowArmControls"), Settings->bShowArmControls);
	UI->SetPropertyAsBool(TEXT("Settings.ShowCameraPoses"), Settings->bShowCameraPoses);
	UI->SetPropertyAsBool(TEXT("Settings.DoubleTapDragZoom"), Settings->bDoubleTapDragZoom);
	UI->SetPropertyAsBool(TEXT("Settings.TapOffToDeselect"), Settings->bTapOffToDeselect);
	UI->SetPropertyAsBool(TEXT("Settings.RobotControlsCameraOverlay"), Settings->bRobotControlsCameraOverlay);
	UI->SetPropertyAsByte(TEXT("Settings.CameraOverlayFit"), static_cast<uint8>(Settings->CameraOverlayFit));
	UI->SetPropertyAsByte(TEXT("Settings.DetectionBoxStyle"), static_cast<uint8>(Settings->DetectionBoxStyle));
	UI->SetPropertyAsByte(TEXT("Settings.ZoneStyle"), static_cast<uint8>(Settings->ZoneStyle));
	UI->SetPropertyAsByte(TEXT("Settings.MapStyle"), static_cast<uint8>(Settings->MapStyle));
	UI->SetPropertyAsFloat(TEXT("Settings.MapColourAmount"), Settings->MapColourAmount);
	UI->SetPropertyAsFloat(TEXT("Settings.MapFlatHue"), Settings->MapFlatHue);
	UI->SetPropertyAsFloat(TEXT("Settings.MapFlatOpacity"), Settings->MapFlatOpacity);
}
