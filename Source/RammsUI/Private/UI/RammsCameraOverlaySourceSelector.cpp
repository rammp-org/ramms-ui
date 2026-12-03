// RammsCameraOverlaySourceSelector.cpp

#include "UI/RammsCameraOverlaySourceSelector.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/SizeBox.h"
#include "Engine/Engine.h"
#include "RammsBridgeSubsystem.h"
#include "UI/RammsCameraWidget.h"
#include "UI/RammsSettingsControls.h"
#include "RammsSettingsTheme.h"

#define LOCTEXT_NAMESPACE "RammsCameraOverlaySourceSelector"

namespace
{
	// The options, in order: the robot's view, the scene camera.
	ERammsCameraStreamSet SourceAt(int32 Index)
	{
		return Index == 1 ? ERammsCameraStreamSet::Scene : ERammsCameraStreamSet::EngineOverlay;
	}

	int32 IndexOf(ERammsCameraStreamSet Source)
	{
		return Source == ERammsCameraStreamSet::Scene ? 1 : 0;
	}
}

void URammsCameraOverlaySourceSelector::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree)
	{
		return;
	}
	// A fixed width: the choice lays its options out in the width it is given (two side by side, or
	// one above the other when they don't fit), so it must be given one rather than shrink to them.
	Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SourceBox"));
	Box->SetWidthOverride(SelectorWidth);
	WidgetTree->RootWidget = Box;

	// A solid backing, so the choice reads the same over any image.
	UBorder* Backing = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("SourceBacking"));
	Backing->SetBrush(RammsSettingsTheme::RoundedBrush(FLinearColor(0.06f, 0.08f, 0.12f, 0.88f), RammsSettingsTheme::ControlRadius + 9.0f));
	Backing->SetPadding(FMargin(3.0f));
	Box->SetContent(Backing);

	Segmented = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass(), TEXT("SourceChoice"));
	Backing->SetContent(Segmented);
	Segmented->SetOptions({ LOCTEXT("RobotView", "Robot view"), LOCTEXT("SceneCamera", "Scene camera") });
	Segmented->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) { SelectSource(SourceAt(Index)); });
}

void URammsCameraOverlaySourceSelector::NativeConstruct()
{
	Super::NativeConstruct();
	FindCamera();
	ShowSelection();
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->OnCameraFeedRequested.AddUniqueDynamic(this, &URammsCameraOverlaySourceSelector::HandleCameraFeedRequested);
	}
}

void URammsCameraOverlaySourceSelector::NativeDestruct()
{
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->OnCameraFeedRequested.RemoveDynamic(this, &URammsCameraOverlaySourceSelector::HandleCameraFeedRequested);
	}
	Super::NativeDestruct();
}

FReply URammsCameraOverlaySourceSelector::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Its options take their own presses first; what is left (the backing) stops here.
	return FReply::Handled();
}

FReply URammsCameraOverlaySourceSelector::NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InTouchEvent)
{
	return FReply::Handled();
}

void URammsCameraOverlaySourceSelector::FindCamera()
{
	if (Camera.IsValid())
	{
		return;
	}
	// The user widget this sits in (the overlay): its tree holds the camera.
	const UUserWidget* Host = GetTypedOuter<UUserWidget>();
	if (!Host || !Host->WidgetTree)
	{
		return;
	}
	Host->WidgetTree->ForEachWidget([this](UWidget* Widget) {
		if (!Camera.IsValid())
		{
			if (URammsCameraWidget* Found = Cast<URammsCameraWidget>(Widget))
			{
				Camera = Found;
			}
		}
	});
}

void URammsCameraOverlaySourceSelector::ShowSelection()
{
	if (Segmented)
	{
		Segmented->SetSelectedIndex(IndexOf(GetSelectedSource()));
	}
}

ERammsCameraStreamSet URammsCameraOverlaySourceSelector::GetSelectedSource() const
{
	const URammsCameraWidget* Found = Camera.Get();
	return Found && Found->GetStreamSet() == ERammsCameraStreamSet::Scene ? ERammsCameraStreamSet::Scene : ERammsCameraStreamSet::EngineOverlay;
}

void URammsCameraOverlaySourceSelector::SelectSource(ERammsCameraStreamSet Source)
{
	FindCamera();
	URammsCameraWidget* Found = Camera.Get();
	const ERammsCameraStreamSet Wanted = Source == ERammsCameraStreamSet::Scene ? ERammsCameraStreamSet::Scene : ERammsCameraStreamSet::EngineOverlay;
	if (Found && Found->GetStreamSet() != Wanted)
	{
		Found->SetStreamSet(Wanted);
	}
	ShowSelection();
}

void URammsCameraOverlaySourceSelector::HandleCameraFeedRequested(bool bOpen)
{
	const URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr;
	if (bOpen && bRobotViewWhenRobotOpens && Bridge && !Bridge->IsCameraFeedRequestFromUser())
	{
		SelectSource(ERammsCameraStreamSet::EngineOverlay);
	}
}

#undef LOCTEXT_NAMESPACE
