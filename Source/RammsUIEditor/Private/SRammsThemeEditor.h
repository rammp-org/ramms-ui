// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RammsThemeTokens.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class IDetailsView;
class SBox;
class SVerticalBox;
class URammsControlSurfacePanel;
class URammsThemePreviewRobot;
class URammsUIStyle;

/**
 * The theme editor (Tools > RAMMS Theme Editor): a theme's values, the robot panel drawn in it, and its
 * details, side by side.
 *
 * - Every edit shows at once in the preview, and on the HUD in PIE (which rebuilds from an edited theme).
 * - Pick a value in the list to point it out: it turns loud (magenta, larger) in the preview, and on the HUD
 *   in PIE with "Point out in PIE", blinking against its own value; the details row is highlighted; the list
 *   below says where the C++ reads it (double-click opens the line).
 * - The preview's robot is a capture of a robot's controls ("Robot from PIE" takes the one playing).
 */
class SRammsThemeEditor : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SRammsThemeEditor) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SRammsThemeEditor() override;

	void SetTheme(URammsUIStyle* Theme);

	/** Pick the value at Path (Colors.Primary) as a click in the list would; an empty or unknown path picks none. */
	void PointOut(const FString& Path);

	/** Preview the controls of the robot playing in PIE, saved for next time (Saved/RammsUI/ThemePreviewRobot.json). */
	FReply CaptureRobotFromPIE();

	// FGCObject
	virtual void	AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("SRammsThemeEditor"); }

private:
	using FTokenPtr = TSharedPtr<FRammsThemeToken>;
	using FUsePtr = TSharedPtr<FRammsThemeUse>;

	TSharedRef<SWidget>	  MakeToolbar();
	TSharedRef<ITableRow> MakeTokenRow(FTokenPtr Token, const TSharedRef<STableViewBase>& Owner);
	TSharedRef<ITableRow> MakeUseRow(FUsePtr Use, const TSharedRef<STableViewBase>& Owner);
	void				  OnTokenSelected(FTokenPtr Token, ESelectInfo::Type How);
	void				  OnUseOpened(FUsePtr Use);
	void				  FilterTokens();

	/** Draw the preview (and the PIE HUD, when pointing out) in the theme as it is now. */
	void Refresh();
	/** The preview in the blink's phase: the panel restyled where it is (a drag on it carries on). */
	void Restyle();
	/** A transient copy of the theme, every property of it (not CopyFrom's list). */
	URammsUIStyle* CopyTheme() const;
	void		   OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	void		   RefreshSoon();
	/** Point the picked value out on the HUD in PIE, or give the HUD its own theme back. */
	void				   RefreshPIE();
	void				   RebuildBoard(URammsUIStyle* Shown);
	URammsUIStyle*		   StyleToShow();
	void				   PushToPIE(URammsUIStyle* Shown);
	void				   ClearPIE();
	void				   LoadRobot();
	FReply				   SaveTheme();
	EActiveTimerReturnType Blink(double Time, float Delta);
	void				   OnStyleEdited(URammsUIStyle* Edited);

	TObjectPtr<URammsUIStyle> Theme;
	TObjectPtr<URammsUIStyle> LoudCopy;
	/** What the HUD in PIE shows while a value is pointed out: steady (rebuilding the HUD as the preview blinks
	 *  would make it flicker), made again on an edit. */
	TObjectPtr<URammsUIStyle>			  PIECopy;
	TObjectPtr<URammsThemePreviewRobot>	  Robot;
	TObjectPtr<URammsControlSurfacePanel> Panel;

	TArray<FTokenPtr>				 Tokens;
	TArray<FTokenPtr>				 Shown;
	TArray<FUsePtr>					 SelectedUses;
	FTokenPtr						 Selected;
	FString							 Filter;
	TSharedPtr<SListView<FTokenPtr>> TokenList;
	TSharedPtr<SListView<FUsePtr>>	 UseList;
	TSharedPtr<IDetailsView>		 Details;
	TSharedPtr<SBox>				 PanelSlot;
	TSharedPtr<SVerticalBox>		 Board;

	bool						 bBlink = true;
	bool						 bLoudPhase = true;
	bool						 bPointOutInPIE = true;
	bool						 bPIEOverridden = false;
	bool						 bRefreshQueued = false;
	FDelegateHandle				 EditedHandle;
	FDelegateHandle				 WorldCleanupHandle;
	FDelegateHandle				 MapOpenedHandle;
	FDelegateHandle				 PIEStartedHandle;
	FDelegateHandle				 PIEEndedHandle;
	TSharedPtr<class SSearchBox> SearchBox;
};
