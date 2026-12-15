// Copyright Epic Games, Inc. All Rights Reserved.

#include "SRammsThemeEditor.h"
#include "RammsThemePreviewRobot.h"
#include "RammsControlHUDSettings.h"
#include "RammsControlHUDSubsystem.h"
#include "RammsControlSurfaceRegistry.h"
#include "UI/RammsControlSurfacePanel.h"
#include "UI/RammsUIStyle.h"
#include "Blueprint/UserWidget.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "FileHelpers.h"
#include "IDetailsView.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#include "PropertyPath.h"
#include "SourceCodeNavigation.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "RammsThemeEditor"

namespace
{
	FString SavedRobotPath()
	{
		return FPaths::ProjectSavedDir() / TEXT("RammsUI/ThemePreviewRobot.json");
	}

	FString PluginRobotPath()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("RammsUI"));
		return Plugin ? Plugin->GetBaseDir() / TEXT("Resources/ThemePreview/PreviewRobot.json") : FString();
	}

	UWorld* FirstPIEWorld()
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.WorldType == EWorldType::PIE ? Context.World() : nullptr;
			if (World && World->GetNetMode() != NM_DedicatedServer && World->GetGameInstance() && World->GetGameInstance()->GetFirstLocalPlayerController())
			{
				return World; // a player's world, not a server's
			}
		}
		return nullptr;
	}

	template <typename F>
	void ForEachPIEHud(F&& Visit)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UGameInstance* Game = Context.WorldType == EWorldType::PIE && Context.World() ? Context.World()->GetGameInstance() : nullptr;
			if (!Game)
			{
				continue;
			}
			for (ULocalPlayer* Player : Game->GetLocalPlayers())
			{
				if (URammsControlHUDSubsystem* Hud = Player ? Player->GetSubsystem<URammsControlHUDSubsystem>() : nullptr)
				{
					Visit(Hud);
				}
			}
		}
	}

	TSharedRef<SWidget> Heading(const FText& Text)
	{
		return SNew(STextBlock).Text(Text).Font(FAppStyle::GetFontStyle("BoldFont")).Margin(FMargin(0, 10, 0, 4));
	}
} // namespace

void SRammsThemeEditor::Construct(const FArguments& InArgs)
{
	Tokens = RammsThemeTokens::Indexed(false);
	Shown = Tokens;
	LoadRobot();
	EditedHandle = URammsUIStyle::OnStyleEdited.AddSP(this, &SRammsThemeEditor::OnStyleEdited);
	// The preview panel lives in the editor world: let it go with that world, and build it again in the next.
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddSP(this, &SRammsThemeEditor::OnWorldCleanup);
	MapOpenedHandle = FEditorDelegates::OnMapOpened.AddLambda([this](const FString&, bool) { Refresh(); });
	// A HUD in a PIE started after the pick points it out too; one that ended holds no override of ours.
	PIEStartedHandle = FEditorDelegates::PostPIEStarted.AddLambda([this](bool) { RefreshPIE(); });
	PIEEndedHandle = FEditorDelegates::EndPIE.AddLambda([this](bool) { bPIEOverridden = false; });

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs	   Args;
	Args.bHideSelectionTip = true;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Details = PropertyEditor.CreateDetailView(Args);

	ChildSlot
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6)[MakeToolbar()]
			+ SVerticalBox::Slot().FillHeight(1.0f)
				  [SNew(SSplitter)
					  + SSplitter::Slot().Value(0.3f)
							[SNew(SSplitter).Orientation(Orient_Vertical)
								+ SSplitter::Slot().Value(0.65f)
									  [SNew(SVerticalBox)
										  + SVerticalBox::Slot().AutoHeight().Padding(4)
												[SAssignNew(SearchBox, SSearchBox).HintText(LOCTEXT("Search", "Find a value (Colors.Primary, Body, Thumb ...)")).OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString(); FilterTokens(); })]
										  + SVerticalBox::Slot().FillHeight(1.0f)
												[SAssignNew(TokenList, SListView<FTokenPtr>)
														.ListItemsSource(&Shown)
														.SelectionMode(ESelectionMode::Single)
														.OnGenerateRow(this, &SRammsThemeEditor::MakeTokenRow)
														.OnSelectionChanged(this, &SRammsThemeEditor::OnTokenSelected)]]
								+ SSplitter::Slot().Value(0.35f)
									  [SNew(SVerticalBox)
										  + SVerticalBox::Slot().AutoHeight().Padding(4)
												[SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] {
													if (!Selected)
													{
														return LOCTEXT("PickOne", "Pick a value to point it out and to see where the C++ reads it.");
													}
													return FText::Format(LOCTEXT("UsedIn", "{0}: read in {1} places (double-click to open)"), FText::FromString(Selected->Path()), SelectedUses.Num());
												})]
										  + SVerticalBox::Slot().FillHeight(1.0f)
												[SAssignNew(UseList, SListView<FUsePtr>)
														.ListItemsSource(&SelectedUses)
														.OnGenerateRow(this, &SRammsThemeEditor::MakeUseRow)
														.OnMouseButtonDoubleClick(this, &SRammsThemeEditor::OnUseOpened)]]]
					  + SSplitter::Slot().Value(0.4f)
							[SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder")).Padding(10)[SNew(SScrollBox) + SScrollBox::Slot()[Heading(LOCTEXT("RobotPanel", "Robot panel"))] + SScrollBox::Slot()[SNew(STextBlock).ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true).Text_Lambda([this] { return FText::Format(LOCTEXT("RobotFrom", "Robot: {0}. The tray, status strip and panel frames are on the HUD in PIE."), FText::FromString(Robot ? FPaths::GetCleanFilename(Robot->LoadedFrom) : FString())); })] + SScrollBox::Slot().Padding(0, 6)[SAssignNew(PanelSlot, SBox).WidthOverride(420.0f).HeightOverride(620.0f).HAlign(HAlign_Fill)] + SScrollBox::Slot()[SAssignNew(Board, SVerticalBox)]]]
					  + SSplitter::Slot().Value(0.3f)[Details.ToSharedRef()]]];

	URammsUIStyle* Initial = GetDefault<URammsControlHUDSettings>()->Style.LoadSynchronous();
	SetTheme(Initial);
	RegisterActiveTimer(0.6f, FWidgetActiveTimerDelegate::CreateSP(this, &SRammsThemeEditor::Blink));
}

SRammsThemeEditor::~SRammsThemeEditor()
{
	URammsUIStyle::OnStyleEdited.Remove(EditedHandle);
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
	FEditorDelegates::PostPIEStarted.Remove(PIEStartedHandle);
	FEditorDelegates::EndPIE.Remove(PIEEndedHandle);
	if (bPIEOverridden && GEngine)
	{
		ClearPIE();
	}
}

void SRammsThemeEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Theme);
	Collector.AddReferencedObject(LoudCopy);
	Collector.AddReferencedObject(PIECopy);
	Collector.AddReferencedObject(Robot);
	Collector.AddReferencedObject(Panel);
}

TSharedRef<SWidget> SRammsThemeEditor::MakeToolbar()
{
	const auto Check = [](const FText& Label, const FText& Tip, bool* Value, TFunction<void()> Then) {
		return SNew(SCheckBox)
			.ToolTipText(Tip)
			.IsChecked_Lambda([Value] { return *Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Value, Then](ECheckBoxState State) { *Value = State == ECheckBoxState::Checked; Then(); })
				[SNew(STextBlock).Text(Label)];
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(STextBlock).Text(LOCTEXT("Theme", "Theme"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			  [SNew(SBox).WidthOverride(320.0f)
					  [SNew(SObjectPropertyEntryBox)
							  .AllowedClass(URammsUIStyle::StaticClass())
							  .AllowClear(false)
							  .DisplayThumbnail(false)
							  .ObjectPath_Lambda([this] { return Theme ? Theme->GetPathName() : FString(); })
							  .OnObjectChanged_Lambda([this](const FAssetData& Asset) { SetTheme(Cast<URammsUIStyle>(Asset.GetAsset())); })]]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			  [SNew(SButton).Text(LOCTEXT("Save", "Save")).ToolTipText(LOCTEXT("SaveTip", "Save the theme asset")).IsEnabled_Lambda([this] { return Theme && Theme->GetPackage()->IsDirty(); }).OnClicked(this, &SRammsThemeEditor::SaveTheme)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			  [SNew(SButton).Text(LOCTEXT("Capture", "Robot from PIE")).ToolTipText(LOCTEXT("CaptureTip", "Preview the controls of the robot playing in PIE (saved in Saved/RammsUI/ThemePreviewRobot.json)")).IsEnabled_Lambda([] { return FirstPIEWorld() != nullptr; }).OnClicked(this, &SRammsThemeEditor::CaptureRobotFromPIE)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			  [SNew(SButton).Text(LOCTEXT("Rescan", "Rescan source")).ToolTipText(LOCTEXT("RescanTip", "Find again where the C++ reads each value (read once per editor session)")).OnClicked_Lambda([this] {
				  Tokens = RammsThemeTokens::Indexed(true);
				  Selected = nullptr;
				  SelectedUses.Reset();
				  UseList->RequestListRefresh();
				  FilterTokens();
				  return FReply::Handled();
			  })]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 6, 0)[Check(LOCTEXT("Blink", "Blink"), LOCTEXT("BlinkTip", "A picked value blinks between loud and its own"), &bBlink, [this] { bLoudPhase = true; Refresh(); })]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)[Check(LOCTEXT("InPIE", "Point out in PIE"), LOCTEXT("InPIETip", "A picked value is pointed out on the HUD in PIE too (steady: it does not blink there)"), &bPointOutInPIE, [this] { RefreshPIE(); })];
}

TSharedRef<ITableRow> SRammsThemeEditor::MakeTokenRow(FTokenPtr Token, const TSharedRef<STableViewBase>& Owner)
{
	const bool bColour = Token->Colour(Theme).IsSet();
	return SNew(STableRow<FTokenPtr>, Owner)
		.ToolTipText_Lambda([this, Token] { return FText::FromString(FString::Printf(TEXT("%s = %s\nRead in %d places"), *Token->Path(), *Token->Describe(Theme), Token->Uses.Num())); })
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)[SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)[SNew(SImage).Visibility(bColour ? EVisibility::Visible : EVisibility::Hidden).Image(FAppStyle::GetBrush("WhiteBrush")).ColorAndOpacity_Lambda([this, Token] { return FSlateColor(Token->Colour(Theme).Get(FLinearColor::Transparent)); })]]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 2)[SNew(STextBlock).Text(FText::FromString(Token->Group + TEXT("."))).ColorAndOpacity(FSlateColor::UseSubduedForeground())]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Token->Name))]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[SNew(SBox).MaxDesiredWidth(120.0f)[SNew(STextBlock).Text_Lambda([this, Token] { return FText::FromString(Token->Describe(Theme)); }).ColorAndOpacity(FSlateColor::UseSubduedForeground())]]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[SNew(SBox).MinDesiredWidth(28.0f).HAlign(HAlign_Right)[SNew(STextBlock).Text(FText::AsNumber(Token->Uses.Num())).ColorAndOpacity(Token->Uses.Num() == 0 ? FSlateColor(FLinearColor(0.9f, 0.5f, 0.2f)) : FSlateColor::UseForeground()).ToolTipText(Token->Uses.Num() == 0 ? LOCTEXT("Unused", "No C++ reads this by name") : FText())]]];
}

TSharedRef<ITableRow> SRammsThemeEditor::MakeUseRow(FUsePtr Use, const TSharedRef<STableViewBase>& Owner)
{
	const FString Where = FString::Printf(TEXT("%s:%d%s"), *FPaths::GetCleanFilename(Use->ShortFile), Use->Line, Use->bWholeGroup ? TEXT("  (whole group)") : TEXT(""));
	return SNew(STableRow<FUsePtr>, Owner)
		.ToolTipText(FText::FromString(Use->ShortFile + TEXT("\n") + Use->Code))
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
					  [SNew(SHorizontalBox)
						  + SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).Text(FText::FromString(Use->Function.IsEmpty() ? FString(TEXT("(file scope)")) : Use->Function))]
						  + SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right)[SNew(STextBlock).Text(FText::FromString(Where)).ColorAndOpacity(FSlateColor::UseSubduedForeground())]]
				+ SVerticalBox::Slot().AutoHeight().Padding(12, 0, 0, 4)
					  [SNew(STextBlock).Text(FText::FromString(Use->Code)).Font(FAppStyle::GetFontStyle("MonoFont")).ColorAndOpacity(FSlateColor::UseSubduedForeground())]];
}

void SRammsThemeEditor::FilterTokens()
{
	Shown.Reset();
	for (const FTokenPtr& Token : Tokens)
	{
		if (Filter.IsEmpty() || Token->Path().Contains(Filter))
		{
			Shown.Add(Token);
		}
	}
	TokenList->RequestListRefresh();
}

void SRammsThemeEditor::OnTokenSelected(FTokenPtr Token, ESelectInfo::Type)
{
	Selected = Token;
	SelectedUses = Token ? Token->Uses : TArray<FUsePtr>();
	UseList->RequestListRefresh();
	if (Token && Details)
	{
		TSharedRef<FPropertyPath> Path = FPropertyPath::CreateEmpty();
		Path->AddProperty(FPropertyInfo(Token->GroupProperty));
		if (Token->Property != Token->GroupProperty)
		{
			Path->AddProperty(FPropertyInfo(Token->Property));
		}
		Details->HighlightProperty(*Path);
	}
	bLoudPhase = true;
	Refresh();
	RefreshPIE();
}

void SRammsThemeEditor::PointOut(const FString& Path)
{
	const FTokenPtr* Found = Tokens.FindByPredicate([&Path](const FTokenPtr& Token) { return Token->Path() == Path; });
	if (!Found)
	{
		TokenList->ClearSelection();
		OnTokenSelected(nullptr, ESelectInfo::Direct);
		return;
	}
	if (!Shown.Contains(*Found))
	{
		SearchBox->SetText(FText::GetEmpty()); // clears the filter too
		Filter.Reset();
		FilterTokens();
	}
	TokenList->SetSelection(*Found);
	TokenList->RequestScrollIntoView(*Found);
}

void SRammsThemeEditor::OnUseOpened(FUsePtr Use)
{
	if (Use)
	{
		FSourceCodeNavigation::OpenSourceFile(Use->File, Use->Line);
	}
}

void SRammsThemeEditor::SetTheme(URammsUIStyle* InTheme)
{
	Theme = InTheme;
	Details->SetObject(Theme);
	if (TokenList)
	{
		TokenList->RebuildList(); // rows read the theme
	}
	Refresh();
	RefreshPIE();
}

URammsUIStyle* SRammsThemeEditor::StyleToShow()
{
	if (!Theme || !Selected || (bBlink && !bLoudPhase))
	{
		return Theme;
	}
	LoudCopy = CopyTheme();
	return Selected->MakeLoud(LoudCopy) ? LoudCopy.Get() : Theme.Get();
}

void SRammsThemeEditor::Refresh()
{
	bRefreshQueued = false;
	URammsUIStyle* Drawn = StyleToShow();
	UWorld*		   World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (PanelSlot && World && Drawn && Robot)
	{
		const FName Tab = Panel ? Panel->GetSelectedTab() : NAME_None;
		Panel = CreateWidget<URammsControlSurfacePanel>(World, URammsControlSurfacePanel::StaticClass());
		if (Panel)
		{
			Panel->bAutoFindSurface = false;
			Panel->TargetSurface = Robot;
			Panel->SetStyle(Drawn);
			if (!Tab.IsNone())
			{
				Panel->SelectTab(Tab);
			}
			PanelSlot->SetContent(Panel->TakeWidget());
		}
	}
	RebuildBoard(Drawn);
}

URammsUIStyle* SRammsThemeEditor::CopyTheme() const
{
	URammsUIStyle* Copy = DuplicateObject<URammsUIStyle>(Theme, GetTransientPackage());
	Copy->ClearFlags(RF_Public | RF_Standalone); // collected once nothing draws with it
	Copy->SetFlags(RF_Transient);
	return Copy;
}

void SRammsThemeEditor::Restyle()
{
	URammsUIStyle* Drawn = StyleToShow();
	if (Panel && Drawn)
	{
		Panel->SetStyle(Drawn);
	}
	RebuildBoard(Drawn);
}

void SRammsThemeEditor::OnWorldCleanup(UWorld* World, bool, bool)
{
	if (Panel && Panel->GetWorld() == World)
	{
		PanelSlot->SetContent(SNullWidget::NullWidget);
		Panel = nullptr;
	}
}

void SRammsThemeEditor::RefreshPIE()
{
	if (Theme && Selected && bPointOutInPIE)
	{
		PIECopy = CopyTheme();
		Selected->MakeLoud(PIECopy);
		PushToPIE(PIECopy);
	}
	else if (bPIEOverridden)
	{
		ClearPIE();
	}
}

void SRammsThemeEditor::RefreshSoon()
{
	if (bRefreshQueued)
	{
		return;
	}
	bRefreshQueued = true;
	RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float) {
		Refresh();
		RefreshPIE();
		return EActiveTimerReturnType::Stop;
	}));
}

void SRammsThemeEditor::RebuildBoard(URammsUIStyle* Drawn)
{
	if (!Board)
	{
		return;
	}
	Board->ClearChildren();
	if (!Drawn)
	{
		return;
	}
	const FLinearColor Background = Drawn->Colors.Background;
	Board->AddSlot().AutoHeight()[Heading(LOCTEXT("Colours", "Colours (contrast on Background)"))];
	TSharedRef<SWrapBox>	 Swatches = SNew(SWrapBox).UseAllottedSize(true);
	TSharedRef<SVerticalBox> Type = SNew(SVerticalBox);
	for (const FTokenPtr& Token : Tokens)
	{
		if (TOptional<FLinearColor> C = Token->Colour(Drawn); C && Token->Group == TEXT("Colors"))
		{
			FLinearColor Opaque = *C;
			Opaque.A = 1.0f;
			Swatches->AddSlot().Padding(3)
				[SNew(SBox).WidthOverride(124.0f)
						[SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(Background.R, Background.G, Background.B, 1.0f)).Padding(6)[SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(26.0f)[SNew(SImage).Image(FAppStyle::GetBrush("WhiteBrush")).ColorAndOpacity(FSlateColor(*C))]] + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[SNew(STextBlock).Text(FText::FromString(Token->Name)).ColorAndOpacity(Drawn->Colors.TextPrimary)] + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).ColorAndOpacity(Drawn->Colors.TextSecondary).Text(FText::FromString(FString::Printf(TEXT("%s  %.1f:1"), *Token->Describe(Drawn), RammsThemeTokens::Contrast(Opaque, Background))))]]]];
		}
		const FStructProperty* AsStruct = CastField<FStructProperty>(Token->Property);
		if (Token->Group == TEXT("Typography") && AsStruct && AsStruct->Struct == FSlateFontInfo::StaticStruct())
		{
			const FSlateFontInfo* Font = static_cast<const FSlateFontInfo*>(Token->Value(Drawn));
			if (Font && Font->Size > 0)
			{
				Type->AddSlot().AutoHeight().Padding(0, 2)
					[SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(Drawn->Colors.Surface).Padding(FMargin(8, 4))[SNew(STextBlock).Font(*Font).ColorAndOpacity(Drawn->Colors.TextPrimary).Text(FText::FromString(FString::Printf(TEXT("%s, %g: Curb crossing paused"), *Token->Name, Font->Size)))]];
			}
		}
	}
	Board->AddSlot().AutoHeight()[Swatches];
	Board->AddSlot().AutoHeight()[Heading(LOCTEXT("Type", "Type"))];
	Board->AddSlot().AutoHeight()[Type];
}

void SRammsThemeEditor::PushToPIE(URammsUIStyle* Drawn)
{
	ForEachPIEHud([this, Drawn](URammsControlHUDSubsystem* Hud) {
		Hud->SetStyleOverride(Drawn);
		bPIEOverridden = true;
	});
}

void SRammsThemeEditor::ClearPIE()
{
	ForEachPIEHud([this](URammsControlHUDSubsystem* Hud) {
		if (Hud->GetStyleOverride() == PIECopy) // not another tool's
		{
			Hud->SetStyleOverride(nullptr);
		}
	});
	bPIEOverridden = false;
}

EActiveTimerReturnType SRammsThemeEditor::Blink(double, float)
{
	if (Selected && bBlink)
	{
		bLoudPhase = !bLoudPhase;
		Restyle();
	}
	return EActiveTimerReturnType::Continue;
}

void SRammsThemeEditor::OnStyleEdited(URammsUIStyle* Edited)
{
	if (Edited && Edited == Theme)
	{
		RefreshSoon();
	}
}

void SRammsThemeEditor::LoadRobot()
{
	Robot = NewObject<URammsThemePreviewRobot>(GetTransientPackage(), NAME_None, RF_Transient);
	for (const FString& Path : { SavedRobotPath(), PluginRobotPath() })
	{
		FString Error;
		if (!Path.IsEmpty() && FPaths::FileExists(Path) && Robot->Load(Path, Error))
		{
			return;
		}
		if (!Error.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("RAMMS theme editor: %s"), *Error);
		}
	}
	Robot->MakeSample();
}

FReply SRammsThemeEditor::CaptureRobotFromPIE()
{
	UWorld*						  World = FirstPIEWorld();
	URammsControlSurfaceRegistry* Registry = World ? World->GetSubsystem<URammsControlSurfaceRegistry>() : nullptr;
	UObject*					  Source = Registry ? Registry->FindControlSurface() : nullptr;
	if (!Source)
	{
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NoRobot", "No robot with controls is playing in PIE."));
		return FReply::Handled();
	}
	const FString Path = SavedRobotPath();
	if (!FFileHelper::SaveStringToFile(URammsThemePreviewRobot::Capture(Source), *Path))
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("NoSave", "Could not write {0}."), FText::FromString(Path)));
		return FReply::Handled();
	}
	LoadRobot();
	Refresh();
	return FReply::Handled();
}

FReply SRammsThemeEditor::SaveTheme()
{
	if (Theme)
	{
		UEditorLoadingAndSavingUtils::SavePackages({ Theme->GetPackage() }, true);
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
