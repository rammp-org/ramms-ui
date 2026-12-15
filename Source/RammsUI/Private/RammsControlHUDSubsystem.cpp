// Copyright Epic Games, Inc. All Rights Reserved.

#include "RammsControlHUDSubsystem.h"
#include "RammsControlHUDSettings.h"
#include "RammsUISubsystem.h"
#include "RammsControlSurfaceRegistry.h"
#include "UI/RammsControlSurfacePanel.h"
#include "UI/RammsLayoutHost.h"
#include "UI/RammsSimLayout.h"
#include "UI/RammsSurfaceJoystick.h"
#include "UI/RammsCameraCapturePanel.h"
#include "UI/RammsUIStyle.h"
#include "Blueprint/UserWidget.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace
{
	const TCHAR* DefaultThemePath = TEXT("/RammsUI/UI/UI_DarkTheme.UI_DarkTheme");
}

URammsControlHUDSettings::URammsControlHUDSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("Ramms Control HUD");
	// The plugin's dark theme asset: its fonts carry the glyph fallbacks the
	// widgets' icon characters (arrows, minus sign, reset) need. The
	// code-built CreateDefaultDarkTheme uses bare FCoreStyle fonts, which
	// render those as missing-glyph boxes.
	Style = TSoftObjectPtr<URammsUIStyle>(FSoftObjectPath(DefaultThemePath));

	// Sim look defaults. Group names are the ones RammsCore's contributors use.
	const auto Tab = [this](const TCHAR* Name, std::initializer_list<const TCHAR*> Groups) {
		FRammsHudTab& NewTab = Tabs.AddDefaulted_GetRef();
		NewTab.Name = FName(Name);
		for (const TCHAR* Group : Groups)
		{
			NewTab.Groups.Add(FName(Group));
		}
	};
	Tab(TEXT("Drive"), { TEXT("Drive") });
	Tab(TEXT("Safety"), { TEXT("Safety") });
	Tab(TEXT("Curb"), { TEXT("Curb") });
	Tab(TEXT("Chassis"), { TEXT("Casters"), TEXT("Lift"), TEXT("Linkage"), TEXT("Seat") });
	Tab(TEXT("Arm"), { TEXT("Arm"), TEXT("Gripper") });
	Tab(TEXT("View"), { TEXT("Camera"), TEXT("Curb view") });
	Tab(TEXT("Sim"), { TEXT("Simulation"), TEXT("Sim"), TEXT("Sim Debug") });
	PrimaryControls = { TEXT("curb.negotiate"), TEXT("sim.robot.load") };
	DangerControls = { TEXT("curb.abort"), TEXT("sim.reset"), TEXT("*.estop"), TEXT("*.stop"), TEXT("*.power_loss") };
	GoControls = { TEXT("safety.reset"), TEXT("safety.power_restore") };
	StatusControls = { FName(TEXT("safety.state")), FName(TEXT("drive.mode")), FName(TEXT("curb.phase")), FName(TEXT("sim.running")) };
	// The robot's stops one click away on every tab, the emergency stop first; then the sim's pause.
	TrayControls = { FName(TEXT("safety.estop")), FName(TEXT("safety.reset")), FName(TEXT("safety.power_loss")), FName(TEXT("safety.power_restore")),
		FName(TEXT("sim.pause")) };
	// safety.state: 0 running, 1 emergency stop, 2 power lost, 3 both. Two places on the tray, each showing the one
	// action of its pair that the state allows: the e-stop until it is set, then its reset; the power loss while there
	// is power, then the restore. With no power the reset is shown but disabled: the robot refuses it until power is
	// back. (The robot panel's Safety rows are all four, each disabled while it has nothing to do.)
	const auto When = [this](const TCHAR* Control, std::initializer_list<int32> Shown, std::initializer_list<int32> Enabled, const TCHAR* WhyNot = TEXT("")) {
		FRammsHudTrayCondition& Condition = TrayConditions.AddDefaulted_GetRef();
		Condition.Control = FName(Control);
		Condition.WhenControl = FName(TEXT("safety.state"));
		Condition.ShowValues = Shown;
		Condition.WhenValues = Enabled;
		Condition.WhyNot = WhyNot;
	};
	When(TEXT("safety.estop"), { 0, 2 }, { 0, 2 });
	When(TEXT("safety.reset"), { 1, 3 }, { 1 }, TEXT("no power: restore power first, then reset the e-stop"));
	When(TEXT("safety.power_loss"), { 0, 1 }, { 0, 1 });
	When(TEXT("safety.power_restore"), { 2, 3 }, { 2, 3 });
	// The sim's pause in one place, saying what a click does now (sim.running: 1 running, 0 paused).
	const auto Say = [this](const TCHAR* Control, const TCHAR* WhenControl, std::initializer_list<int32> Values, const TCHAR* Label, bool bGo) {
		FRammsHudTrayLabel& Words = TrayLabels.AddDefaulted_GetRef();
		Words.Control = FName(Control);
		Words.WhenControl = FName(WhenControl);
		Words.WhenValues = Values;
		Words.Label = FText::FromString(Label);
		Words.bGo = bGo;
	};
	Say(TEXT("sim.pause"), TEXT("sim.running"), { 1 }, TEXT("Pause"), false);
	Say(TEXT("sim.pause"), TEXT("sim.running"), { 0 }, TEXT("Resume"), true);
}

bool URammsControlHUDSettings::MatchesAny(const TArray<FString>& Patterns, FName Id)
{
	const FString IdString = Id.ToString();
	for (const FString& Pattern : Patterns)
	{
		if (IdString.MatchesWildcard(Pattern, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

URammsControlHUDSubsystem* URammsControlHUDSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	if (const ULocalPlayer* LP = World->GetFirstLocalPlayerFromController())
	{
		return LP->GetSubsystem<URammsControlHUDSubsystem>();
	}
	return nullptr;
}

void URammsControlHUDSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
#if WITH_EDITOR
	StyleEditedHandle = URammsUIStyle::OnStyleEdited.AddUObject(this, &URammsControlHUDSubsystem::HandleStyleEdited);
#endif
}

void URammsControlHUDSubsystem::Deinitialize()
{
#if WITH_EDITOR
	URammsUIStyle::OnStyleEdited.Remove(StyleEditedHandle);
	FTSTicker::RemoveTicker(RebuildTicker);
	RebuildTicker.Reset();
#endif
	DestroyHUD();
	if (UWorld* World = SubscribedWorld.Get())
	{
		if (URammsControlSurfaceRegistry* Reg = World->GetSubsystem<URammsControlSurfaceRegistry>())
		{
			Reg->OnControlSurfaceRegistryChanged.RemoveDynamic(this, &URammsControlHUDSubsystem::OnRegistryChanged);
		}
	}
	SubscribedWorld = nullptr;
	Super::Deinitialize();
}

void URammsControlHUDSubsystem::PlayerControllerChanged(APlayerController* NewPlayerController)
{
	Super::PlayerControllerChanged(NewPlayerController);
	DestroyHUD();
	PC = NewPlayerController;
	if (!NewPlayerController)
	{
		return;
	}
	UWorld* World = NewPlayerController->GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	if (SubscribedWorld.Get() != World)
	{
		if (UWorld* Old = SubscribedWorld.Get())
		{
			if (URammsControlSurfaceRegistry* OldReg = Old->GetSubsystem<URammsControlSurfaceRegistry>())
			{
				OldReg->OnControlSurfaceRegistryChanged.RemoveDynamic(this, &URammsControlHUDSubsystem::OnRegistryChanged);
			}
		}
		if (URammsControlSurfaceRegistry* Reg = World->GetSubsystem<URammsControlSurfaceRegistry>())
		{
			Reg->OnControlSurfaceRegistryChanged.AddUniqueDynamic(this, &URammsControlHUDSubsystem::OnRegistryChanged);
			SubscribedWorld = World;
		}
	}
	TrySpawn();
}

void URammsControlHUDSubsystem::OnRegistryChanged(UObject* /*Provider*/, bool bRegistered)
{
	if (bRegistered && !Host)
	{
		TrySpawn();
	}
}

void URammsControlHUDSubsystem::TrySpawn()
{
	const URammsControlHUDSettings* Settings = GetDefault<URammsControlHUDSettings>();
	APlayerController*				Controller = PC.Get();
	if (!Settings || !Settings->bAutoSpawn || !Controller || !Controller->IsLocalPlayerController() || Host)
	{
		return;
	}
	// Only once a robot is controllable; the registry callback retries.
	UWorld*						  World = Controller->GetWorld();
	URammsControlSurfaceRegistry* Reg = World ? World->GetSubsystem<URammsControlSurfaceRegistry>() : nullptr;
	if (!Reg || Reg->GetControlSurfaceCount() == 0)
	{
		return;
	}
	SpawnHUD();
}

bool URammsControlHUDSubsystem::SpawnHUD()
{
	APlayerController* Controller = PC.Get();
	if (!Controller || !Controller->IsLocalPlayerController())
	{
		return false;
	}
	DestroyHUD();
	const URammsControlHUDSettings* Settings = GetDefault<URammsControlHUDSettings>();

	Host = CreateWidget<URammsLayoutHost>(Controller, URammsLayoutHost::StaticClass());
	if (!Host)
	{
		return false;
	}
	URammsUIStyle* Style = StyleOverride ? StyleOverride.Get() : (Settings ? Settings->Style.LoadSynchronous() : nullptr);
	if (!Style && !StyleOverride && Settings && !Settings->Style.IsNull())
	{
		// The project's theme is gone (not cooked, moved): the plugin's, whose fonts carry the HUD's glyphs.
		UE_LOG(LogTemp, Warning, TEXT("[RammsControlHUD] theme %s did not load; using %s"), *Settings->Style.ToString(), DefaultThemePath);
		Style = LoadObject<URammsUIStyle>(nullptr, DefaultThemePath);
	}
	if (!Style)
	{
		if (URammsUISubsystem* UI = Controller->GetWorld()->GetSubsystem<URammsUISubsystem>())
		{
			Style = UI->GetTheme();
		}
	}
	if (!Style)
	{
		Style = URammsUIStyle::CreateDefaultDarkTheme();
	}
	BuiltFrom = Style;
	if (Settings && Settings->Look == ERammsHudLook::Sim && !Style->IsSimLook())
	{
		// The sim theme's tokens over this theme's fonts (their glyph fallbacks are why the theme is an
		// asset at all). A copy: the asset, which other widgets may share, is left as it is.
		Style = URammsUIStyle::CreateSimTheme(Style);
	}
	Host->Style = Style;

	UClass* LayoutClass = Settings ? Settings->LayoutClass.LoadSynchronous() : nullptr;
	if (!LayoutClass)
	{
		LayoutClass = URammsSimLayout::StaticClass();
	}
	Host->AddLayout(LayoutClass, FName("Sim"));

	if (!Settings || Settings->bShowSurfacePanel)
	{
		SurfacePanel = CreateWidget<URammsControlSurfacePanel>(Controller, URammsControlSurfacePanel::StaticClass());
		if (SurfacePanel)
		{
			if (Settings)
			{
				SurfacePanel->ExpandedGroups = Settings->ExpandedGroups;
			}
			Host->AddPoolWidget(FName("SurfacePanel"), SurfacePanel);
		}
	}
	if (!Settings || Settings->bShowJoystick)
	{
		Joystick = CreateWidget<URammsSurfaceJoystick>(Controller, URammsSurfaceJoystick::StaticClass());
		if (Joystick)
		{
			Joystick->SetRadii(80.0f, 28.0f);
			Host->AddPoolWidget(FName("Joystick"), Joystick);
		}
	}
	// Same shape as the panels above: absent settings means show it, rather than
	// silently hiding the panel whenever the CDO cannot be reached.
	if (!Settings || Settings->bShowCameraCapturePanel)
	{
		CameraCapturePanel = CreateWidget<URammsCameraCapturePanel>(Controller, URammsCameraCapturePanel::StaticClass());
		if (CameraCapturePanel)
		{
			Host->AddPoolWidget(FName("CameraCapturePanel"), CameraCapturePanel);
		}
	}
	Host->AddToPlayerScreen(10);
	if (URammsUISubsystem* UI = Controller->GetWorld()->GetSubsystem<URammsUISubsystem>())
	{
		UI->OnThemeChanged.AddUniqueDynamic(this, &URammsControlHUDSubsystem::HandleThemeChanged);
	}
	Host->TransitionToLayout(FName("Sim"), false);

	// Make the HUD reachable: the game viewport otherwise captures the mouse
	// (game-only input mode, hidden cursor), and the engine's virtual joystick
	// (DefaultTouchInterface, shown whenever the mouse fakes touch in PIE)
	// sits above every widget and swallows presses.
	// Built again for a theme: the player's input is as the first build left it (and a held joystick lets go).
	if (bRebuilding)
	{
		return true;
	}
	if (!Settings || Settings->bReplaceEngineTouchInterface)
	{
		Controller->ActivateTouchInterface(nullptr);
	}
	if (!Settings || Settings->bGameAndUIInputMode)
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Controller->SetInputMode(Mode);
		Controller->bShowMouseCursor = true;
	}
	UE_LOG(LogTemp, Log, TEXT("[RammsControlHUD] spawned for %s (layout %s)"), *Controller->GetName(), *LayoutClass->GetName());
	return true;
}

void URammsControlHUDSubsystem::HandleThemeChanged(URammsUIStyle* NewStyle)
{
	// SetTheme hands its theme to every live widget. For a HUD in the Sim look that is a Classic theme over
	// Sim-built rows -- it used to change colours, now it would change the layout -- so the HUD is built
	// again, which derives the sim theme afresh. (A theme that is itself of the Sim look needs nothing.)
	const URammsControlHUDSettings* Settings = GetDefault<URammsControlHUDSettings>();
	if (Host && Settings && Settings->Look == ERammsHudLook::Sim && !URammsUIStyle::UsesSimLook(NewStyle))
	{
		SpawnHUD();
	}
}

void URammsControlHUDSubsystem::SetStyleOverride(URammsUIStyle* Override)
{
	if (Override == StyleOverride)
	{
		return;
	}
	StyleOverride = Override;
	if (Host)
	{
		Rebuild();
	}
}

void URammsControlHUDSubsystem::Rebuild()
{
	const FName		  Tab = SurfacePanel ? SurfacePanel->GetPickedTab() : NAME_None;
	TGuardValue<bool> Rebuilding(bRebuilding, true);
	if (SpawnHUD() && SurfacePanel && !Tab.IsNone())
	{
		SurfacePanel->SelectTab(Tab); // kept until the new panel builds its tabs
	}
}

#if WITH_EDITOR
void URammsControlHUDSubsystem::HandleStyleEdited(URammsUIStyle* Edited)
{
	// While an override is on, whoever set it shows the edits through it.
	if (!Host || !Edited || StyleOverride || (Edited != BuiltFrom.Get() && Edited != Host->Style) || RebuildTicker.IsValid())
	{
		return;
	}
	TWeakObjectPtr<URammsControlHUDSubsystem> WeakThis(this);
	RebuildTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float) {
		if (URammsControlHUDSubsystem* Self = WeakThis.Get())
		{
			Self->RebuildTicker.Reset();
			if (Self->Host)
			{
				Self->Rebuild();
			}
		}
		return false; // once
	}),
		0.1f);
}
#endif

void URammsControlHUDSubsystem::DestroyHUD()
{
	if (Host)
	{
		Host->RemoveFromParent();
	}
	Host = nullptr;
	SurfacePanel = nullptr;
	Joystick = nullptr;
	CameraCapturePanel = nullptr;
}
