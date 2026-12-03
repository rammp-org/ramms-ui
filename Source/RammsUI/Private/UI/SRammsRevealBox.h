// SRammsRevealBox.h
//
// The Slate side of URammsRevealBox: one child that slides in and out by its render translation (down
// is out). The box takes only the part of the child's height that is on screen, so a widget above it
// in a vertical box gets the rest, and grows and shrinks as the child slides.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SRammsRevealBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRammsRevealBox) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void SetContent(const TSharedRef<SWidget>& InContent);

	/** How far down the child is slid, clamped to its height: the part of it that takes no room. */
	float GetHiddenHeight() const;

	/** The height the box takes now. */
	float GetRevealedHeight() const;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;

protected:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	float LastHiddenHeight = -1.0f;
};
