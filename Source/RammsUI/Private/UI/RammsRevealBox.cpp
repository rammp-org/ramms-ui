// RammsRevealBox.cpp

#include "UI/RammsRevealBox.h"

#include "Components/PanelSlot.h"
#include "SRammsRevealBox.h"

#define LOCTEXT_NAMESPACE "RammsRevealBox"

float URammsRevealBox::GetRevealedHeight() const
{
	return MyRevealBox.IsValid() ? MyRevealBox->GetRevealedHeight() : 0.0f;
}

void URammsRevealBox::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyRevealBox.Reset();
}

#if WITH_EDITOR
const FText URammsRevealBox::GetPaletteCategory()
{
	return LOCTEXT("Panel", "Panel");
}
#endif

TSharedRef<SWidget> URammsRevealBox::RebuildWidget()
{
	MyRevealBox = SNew(SRammsRevealBox);
	if (GetChildrenCount() > 0)
	{
		if (UWidget* Child = GetContentSlot()->Content)
		{
			MyRevealBox->SetContent(Child->TakeWidget());
		}
	}
	return MyRevealBox.ToSharedRef();
}

void URammsRevealBox::OnSlotAdded(UPanelSlot* InSlot)
{
	if (MyRevealBox.IsValid() && InSlot && InSlot->Content)
	{
		MyRevealBox->SetContent(InSlot->Content->TakeWidget());
	}
}

void URammsRevealBox::OnSlotRemoved(UPanelSlot* InSlot)
{
	if (MyRevealBox.IsValid())
	{
		MyRevealBox->SetContent(SNullWidget::NullWidget);
	}
}

#undef LOCTEXT_NAMESPACE
