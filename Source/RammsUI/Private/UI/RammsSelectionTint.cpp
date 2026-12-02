// RammsSelectionTint.cpp

#include "UI/RammsSelectionTint.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"

namespace
{
	FLinearColor WithAlpha(const FLinearColor& Colour, float Alpha)
	{
		return FLinearColor(Colour.R, Colour.G, Colour.B, Alpha);
	}

	void TintOutline(FSlateBrush& Brush, const FLinearColor& Colour)
	{
		if (Brush.OutlineSettings.Width > 0.0f)
		{
			Brush.OutlineSettings.Color = FSlateColor(Colour);
		}
	}
} // namespace

void FRammsSelectionTint::Apply(UUserWidget* Root, bool bSelected, const FLinearColor& Colour, float RingWidth)
{
	if (!Root || !Root->WidgetTree || (!bSelected && !bTinted)
		|| (bSelected && bTinted && Colour.Equals(TintedColour) && RingWidth == TintedRingWidth))
	{
		return; // already drawn that way: setting a style or a brush again would invalidate it for nothing
	}
	Root->WidgetTree->ForEachWidget([&](UWidget* Widget) {
		if (UButton* Button = Cast<UButton>(Widget))
		{
			FDesigned* Look = Designed.Find(Button);
			if (!Look)
			{
				Look = &Designed.Add(Button);
				Look->bButton = true;
				Look->ButtonStyle = Button->GetStyle();
				Look->ButtonBackground = Button->GetBackgroundColor();
			}
			if (bSelected)
			{
				FButtonStyle Style = Look->ButtonStyle;
				TintOutline(Style.Normal, Colour);
				TintOutline(Style.Hovered, Colour);
				TintOutline(Style.Pressed, Colour);
				TintOutline(Style.Disabled, Colour);
				Button->SetStyle(Style);
				if (Look->ButtonBackground.A > 0.0f)
				{
					Button->SetBackgroundColor(WithAlpha(Colour, Look->ButtonBackground.A));
				}
			}
			else
			{
				Button->SetStyle(Look->ButtonStyle);
				Button->SetBackgroundColor(Look->ButtonBackground);
			}
		}
		else if (UBorder* Border = Cast<UBorder>(Widget))
		{
			FDesigned* Look = Designed.Find(Border);
			if (!Look)
			{
				Look = &Designed.Add(Border);
				Look->BorderBrush = Border->Background;
				Look->BorderColour = Border->GetBrushColor();
			}
			if (bSelected && Border->GetContent())
			{
				// A label: its fill stays, so its text stays readable; a ring says it is selected.
				FSlateBrush Brush = Look->BorderBrush;
				Brush.OutlineSettings.Color = FSlateColor(Colour);
				Brush.OutlineSettings.Width = FMath::Max(Brush.OutlineSettings.Width, RingWidth);
				Brush.OutlineSettings.bUseBrushTransparency = false;
				Border->SetBrush(Brush);
				Border->SetBrushColor(Look->BorderColour);
			}
			else if (bSelected)
			{
				Border->SetBrush(Look->BorderBrush);
				if (Look->BorderColour.A > 0.0f)
				{
					Border->SetBrushColor(WithAlpha(Colour, Look->BorderColour.A));
				}
			}
			else
			{
				Border->SetBrush(Look->BorderBrush);
				Border->SetBrushColor(Look->BorderColour);
			}
		}
	});
	bTinted = bSelected;
	TintedColour = Colour;
	TintedRingWidth = RingWidth;
}

void FRammsSelectionTint::Reset(UUserWidget* Root)
{
	if (bTinted)
	{
		Apply(Root, false, FLinearColor::White, 0.0f);
	}
	Designed.Reset();
}
