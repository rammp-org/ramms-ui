// Copyright Epic Games, Inc. All Rights Reserved.

#include "SRammsThemeEditor.h"
#include "UI/RammsUIStyle.h"
#include "ContentBrowserMenuContexts.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "RammsUIEditor"

/** Editor tools for RammsUI: the theme editor, from Tools > RAMMS Theme Editor or a theme asset's menu. */
class FRammsUIEditorModule : public IModuleInterface
{
public:
	static inline const FName TabId = TEXT("RammsThemeEditor");

	virtual void StartupModule() override
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateRaw(this, &FRammsUIEditorModule::SpawnTab)).SetDisplayName(LOCTEXT("TabTitle", "RAMMS Theme Editor")).SetTooltipText(LOCTEXT("TabTip", "Edit a RammsUI theme with the robot panel drawn in it, and see where each value is used")).SetMenuType(ETabSpawnerMenuType::Hidden);
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FRammsUIEditorModule::RegisterMenus));
		OpenCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("ramms.UI.ThemeEditor"),
			TEXT("Open the RAMMS Theme Editor; with an asset path (/Game/UI/Themes/UI_RammsSimTheme), on that theme."),
			FConsoleCommandWithArgsDelegate::CreateLambda([this](const TArray<FString>& Args) {
				OpenWith(Args.Num() > 0 ? LoadObject<URammsUIStyle>(nullptr, *Args[0]) : nullptr);
			}));
		CaptureCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("ramms.UI.ThemeCaptureRobot"),
			TEXT("In the RAMMS Theme Editor, preview the controls of the robot playing in PIE (as its Robot from PIE button)."),
			FConsoleCommandDelegate::CreateLambda([this] {
				OpenWith(nullptr);
				if (TSharedPtr<SRammsThemeEditor> Editor = Open.Pin())
				{
					Editor->CaptureRobotFromPIE();
				}
			}));
		PointCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("ramms.UI.ThemePoint"),
			TEXT("In the RAMMS Theme Editor, point out a value (Colors.Primary, Typography.Body); none clears it."),
			FConsoleCommandWithArgsDelegate::CreateLambda([this](const TArray<FString>& Args) {
				OpenWith(nullptr);
				if (TSharedPtr<SRammsThemeEditor> Editor = Open.Pin())
				{
					Editor->PointOut(Args.Num() > 0 ? Args[0] : FString());
				}
			}));
	}

	virtual void ShutdownModule() override
	{
		IConsoleManager::Get().UnregisterConsoleObject(OpenCommand);
		IConsoleManager::Get().UnregisterConsoleObject(PointCommand);
		IConsoleManager::Get().UnregisterConsoleObject(CaptureCommand);
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
		}
	}

private:
	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&)
	{
		TSharedRef<SRammsThemeEditor> Editor = SNew(SRammsThemeEditor);
		Open = Editor;
		return SNew(SDockTab).TabRole(ETabRole::NomadTab)[Editor];
	}

	void OpenWith(URammsUIStyle* Theme)
	{
		const bool			 bNew = !Open.IsValid();
		TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(TabId);
		TSharedPtr<SWindow>	 Window = Tab ? Tab->GetParentWindow() : nullptr;
		if (bNew && Window && Window != FGlobalTabmanager::Get()->GetRootWindow())
		{
			Window->Resize(FVector2D(1500.0, 950.0)); // a window of its own: room for the three columns
		}
		if (TSharedPtr<SRammsThemeEditor> Editor = Open.Pin(); Editor && Theme)
		{
			Editor->SetTheme(Theme);
		}
	}

	void RegisterMenus()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu*			 Tools = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools");
		Tools->FindOrAddSection("RammsUI", LOCTEXT("RammsSection", "RAMMS"))
			.AddMenuEntry("RammsThemeEditor", LOCTEXT("TabTitle", "RAMMS Theme Editor"), LOCTEXT("TabTip", "Edit a RammsUI theme with the robot panel drawn in it, and see where each value is used"),
				FSlateIcon(), FUIAction(FExecuteAction::CreateRaw(this, &FRammsUIEditorModule::OpenWith, static_cast<URammsUIStyle*>(nullptr))));

		UToolMenu* Assets = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu");
		Assets->AddDynamicSection("RammsTheme", FNewToolMenuDelegate::CreateLambda([this](UToolMenu* Menu) {
			const UContentBrowserAssetContextMenuContext* Context = Menu->FindContext<UContentBrowserAssetContextMenuContext>();
			if (!Context || Context->SelectedAssets.Num() != 1)
			{
				return;
			}
			const FAssetData Asset = Context->SelectedAssets[0];
			const UClass*	 Class = Asset.GetClass();
			if (!Class || !Class->IsChildOf(URammsUIStyle::StaticClass()))
			{
				return;
			}
			Menu->AddSection("RammsTheme", LOCTEXT("RammsSection", "RAMMS"))
				.AddMenuEntry("OpenRammsThemeEditor", LOCTEXT("OpenInEditor", "Open in RAMMS Theme Editor"), LOCTEXT("OpenInEditorTip", "Edit this theme with the robot panel drawn in it"),
					FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([this, Asset] { OpenWith(Cast<URammsUIStyle>(Asset.GetAsset())); })));
		}));
	}

	TWeakPtr<SRammsThemeEditor> Open;
	IConsoleObject*				OpenCommand = nullptr;
	IConsoleObject*				PointCommand = nullptr;
	IConsoleObject*				CaptureCommand = nullptr;
};

IMPLEMENT_MODULE(FRammsUIEditorModule, RammsUIEditor)

#undef LOCTEXT_NAMESPACE
