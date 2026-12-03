// SRammsRevealBox.cpp

#include "SRammsRevealBox.h"

#include "Layout/ArrangedChildren.h"

void SRammsRevealBox::Construct(const FArguments& InArgs)
{
	ChildSlot[InArgs._Content.Widget];
}

void SRammsRevealBox::SetContent(const TSharedRef<SWidget>& InContent)
{
	ChildSlot[InContent];
	Invalidate(EInvalidateWidgetReason::Layout);
}

float SRammsRevealBox::GetHiddenHeight() const
{
	const TSharedRef<SWidget>&				Child = ChildSlot.GetWidget();
	const TOptional<FSlateRenderTransform>& Transform = Child->GetRenderTransform();
	const float								Down = Transform.IsSet() ? static_cast<float>(Transform->GetTranslation().Y) : 0.0f;
	return FMath::Clamp(Down, 0.0f, static_cast<float>(Child->GetDesiredSize().Y));
}

float SRammsRevealBox::GetRevealedHeight() const
{
	return FMath::Max(0.0f, static_cast<float>(ChildSlot.GetWidget()->GetDesiredSize().Y) - GetHiddenHeight());
}

void SRammsRevealBox::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	// The slide is a render transform, which doesn't ask for a new layout by itself.
	const float Hidden = GetHiddenHeight();
	if (!FMath::IsNearlyEqual(Hidden, LastHiddenHeight, 0.01f))
	{
		LastHiddenHeight = Hidden;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

FVector2D SRammsRevealBox::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const TSharedRef<SWidget>& Child = ChildSlot.GetWidget();
	if (Child->GetVisibility() == EVisibility::Collapsed)
	{
		return FVector2D::ZeroVector;
	}
	return FVector2D(Child->GetDesiredSize().X, GetRevealedHeight());
}

void SRammsRevealBox::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	const TSharedRef<SWidget>& Child = ChildSlot.GetWidget();
	if (!ArrangedChildren.Accepts(Child->GetVisibility()))
	{
		return;
	}
	// Laid out higher by as much as the slide pushes it down, so once slid its top meets the box's top:
	// the child appears just where the room it takes begins. Slid further than its height (fully out),
	// it stays that much further down, off the bottom.
	const FVector2D Size(AllottedGeometry.GetLocalSize().X, Child->GetDesiredSize().Y);
	ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Child, FVector2D(0.0, -GetHiddenHeight()), Size));
}
