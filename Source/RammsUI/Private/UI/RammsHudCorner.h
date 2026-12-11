// RammsHudCorner.h
//
// What the round buttons along the bottom of the scene (the zoom button, URammsZoomControl, at the
// right, the view button, URammsViewControl, at the left, and the arm buttons, URammsArmButtons, in
// the middle) share about where they may go: they rise above the engine panel (RAMMS_Panel) while it
// is where they would be, and their cards reach no higher than under the top bar (the bar the
// settings gear is in).

#pragma once

#include "Components/Widget.h"
#include "CoreMinimal.h"
#include "Engine/World.h"
#include "UI/RammsInteractionPanelBase.h"
#include "UI/RammsSettingsButton.h"
#include "UObject/UObjectIterator.h"

namespace RammsHudCorner
{
	/** The engine panels in World and the top bar's settings gear (they come and go with the HUD). */
	inline void FindNeighbours(const UWorld* World, TArray<TWeakObjectPtr<URammsInteractionPanelBase>>& OutPanels, TWeakObjectPtr<UWidget>& OutTopBar)
	{
		OutPanels.Reset();
		for (TObjectIterator<URammsInteractionPanelBase> It; It; ++It)
		{
			if (!It->IsTemplate() && It->GetWorld() == World)
			{
				OutPanels.Add(*It);
			}
		}
		OutTopBar = nullptr;
		for (TObjectIterator<URammsSettingsButton> It; It; ++It)
		{
			if (!It->IsTemplate() && It->GetWorld() == World)
			{
				OutTopBar = *It;
				break;
			}
		}
	}

	/**
	 * How far down MyGeometry a card may reach up to: Gap under the top bar, measured at the settings
	 * gear (which fills the bar's height), or TopReserve where there is no gear to measure.
	 */
	inline float MeasureTopLimit(const UWidget* TopBar, const FGeometry& MyGeometry, float Gap, float TopReserve)
	{
		if (TopBar && TopBar->IsVisible() && TopBar->GetCachedWidget().IsValid())
		{
			const FSlateRect Rect = TopBar->GetTickSpaceGeometry().GetRenderBoundingRect();
			const float		 BarBottom = static_cast<float>(MyGeometry.AbsoluteToLocal(Rect.GetBottomRight()).Y);
			if (BarBottom > 0.0f && BarBottom < MyGeometry.GetLocalSize().Y * 0.5f)
			{
				return BarBottom + Gap;
			}
		}
		return TopReserve;
	}

	/**
	 * How far from the bottom of MyGeometry a row of ButtonSize-tall buttons SpanWidth wide, starting
	 * SpanLeft from the left, goes: BottomMargin, or Gap above an engine panel that is where it would
	 * be there, though no higher than under TopLimit (a panel taller than that is covered at its top,
	 * its title, not at its buttons). Where a panel is drawn, its entrance animation included.
	 */
	inline float BottomClearOfPanelsSpan(const TArray<TWeakObjectPtr<URammsInteractionPanelBase>>& Panels, const FGeometry& MyGeometry,
		float SpanLeft, float SpanWidth, float BottomMargin, float ButtonSize, float Gap, float TopLimit)
	{
		const FVector2D Size = MyGeometry.GetLocalSize();
		float			Bottom = BottomMargin;
		const float		ButtonLeft = SpanLeft;
		const float		ButtonRight = SpanLeft + SpanWidth;
		const float		ButtonTop = static_cast<float>(Size.Y) - BottomMargin - ButtonSize;
		const float		ButtonBottom = static_cast<float>(Size.Y) - BottomMargin;
		for (const TWeakObjectPtr<URammsInteractionPanelBase>& Weak : Panels)
		{
			const URammsInteractionPanelBase* Panel = Weak.Get();
			if (!Panel || !Panel->IsShowing())
			{
				continue;
			}
			const FSlateRect Rect = Panel->GetTickSpaceGeometry().GetRenderBoundingRect();
			const FVector2D	 TopLeft = MyGeometry.AbsoluteToLocal(Rect.GetTopLeft());
			const FVector2D	 BottomRight = MyGeometry.AbsoluteToLocal(Rect.GetBottomRight());
			if (TopLeft.X >= ButtonRight || BottomRight.X <= ButtonLeft || TopLeft.Y >= ButtonBottom || BottomRight.Y <= ButtonTop)
			{
				continue; // not where the button would be
			}
			const float Above = static_cast<float>(Size.Y - TopLeft.Y) + Gap;
			Bottom = FMath::Max(Bottom, FMath::Min(Above, static_cast<float>(Size.Y) - TopLimit - ButtonSize));
		}
		return Bottom;
	}

	/** BottomClearOfPanelsSpan for one ButtonSize button EdgeMargin in from the left (bRight false) or right edge. */
	inline float BottomClearOfPanels(const TArray<TWeakObjectPtr<URammsInteractionPanelBase>>& Panels, const FGeometry& MyGeometry,
		bool bRight, float EdgeMargin, float BottomMargin, float ButtonSize, float Gap, float TopLimit)
	{
		const float Left = bRight ? static_cast<float>(MyGeometry.GetLocalSize().X) - EdgeMargin - ButtonSize : EdgeMargin;
		return BottomClearOfPanelsSpan(Panels, MyGeometry, Left, ButtonSize, BottomMargin, ButtonSize, Gap, TopLimit);
	}
} // namespace RammsHudCorner
