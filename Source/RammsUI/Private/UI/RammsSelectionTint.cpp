// RammsSelectionTint.cpp

#include "UI/RammsSelectionTint.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/RichTextBlock.h"
#include "Components/TextBlock.h"
#include "Engine/DataTable.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"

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

	/**
	 * A rich text style set with every style's text in Colour: made once per set and colour and kept
	 * (rooted) for the run, so selecting and deselecting does not make a table each time.
	 */
	UDataTable* RecolouredStyleSet(UDataTable* Original, const FLinearColor& Colour)
	{
		static const FName RowStructName(TEXT("RichTextStyleRow"));
		if (!Original || !Original->GetRowStruct() || Original->GetRowStruct()->GetFName() != RowStructName)
		{
			return nullptr;
		}
		static TMap<TPair<FObjectKey, FColor>, TWeakObjectPtr<UDataTable>> Made;
		const TPair<FObjectKey, FColor> Key(FObjectKey(Original), Colour.ToFColor(true));
		if (UDataTable* Found = Made.FindRef(Key).Get())
		{
			return Found;
		}
		UDataTable* Copy = DuplicateObject<UDataTable>(Original, GetTransientPackage());
		if (!Copy)
		{
			return nullptr;
		}
		for (const TPair<FName, uint8*>& Row : Copy->GetRowMap())
		{
			reinterpret_cast<FRichTextStyleRow*>(Row.Value)->TextStyle.ColorAndOpacity = FSlateColor(Colour);
		}
		Copy->AddToRoot();
		Made.Add(Key, Copy);
		return Copy;
	}
} // namespace

void FRammsSelectionTint::Apply(UUserWidget* Root, bool bSelected, const FLinearColor& Colour, const FLinearColor& TextColour)
{
	if (!Root || !Root->WidgetTree || (!bSelected && !bTinted)
		|| (bSelected && bTinted && Colour.Equals(TintedColour) && TextColour.Equals(TintedTextColour)))
	{
		return; // already drawn that way: setting a style or a brush again would invalidate it for nothing
	}

	// Buttons and borders first; the text on the filled labels after, once they are known.
	TArray<UWidget*> LabelTexts;
	Root->WidgetTree->ForEachWidget([&](UWidget* Widget) {
		if (UButton* Button = Cast<UButton>(Widget))
		{
			FDesigned* Look = Designed.Find(Button);
			if (!Look)
			{
				Look = &Designed.Add(Button);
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
				Look->BorderColour = Border->GetBrushColor();
			}
			if (Look->BorderColour.A <= 0.0f)
			{
				return; // a container that draws nothing: nothing to fill
			}
			Border->SetBrushColor(bSelected ? WithAlpha(Colour, Look->BorderColour.A) : Look->BorderColour);
			if (Border->GetContent())
			{
				// A label: its text goes dark on the fill, as a 3D box's label does. (ForWidgetAndChildren
				// visits the children only, so it is given the border.)
				UWidgetTree::ForWidgetAndChildren(Border, [&LabelTexts](UWidget* Child) {
					if (Child->IsA<URichTextBlock>() || Child->IsA<UTextBlock>())
					{
						LabelTexts.AddUnique(Child);
					}
				});
			}
		}
	});

	for (UWidget* Text : LabelTexts)
	{
		FDesigned* Look = Designed.Find(Text);
		if (URichTextBlock* Rich = Cast<URichTextBlock>(Text))
		{
			if (!Look)
			{
				Look = &Designed.Add(Rich);
				Look->TextStyleSet = Rich->GetTextStyleSet();
			}
			UDataTable* Designed_ = Look->TextStyleSet.Get();
			UDataTable* Wanted = bSelected ? RecolouredStyleSet(Designed_, TextColour) : Designed_;
			if (Wanted && Rich->GetTextStyleSet() != Wanted)
			{
				Rich->SetTextStyleSet(Wanted);
			}
		}
		else if (UTextBlock* Plain = Cast<UTextBlock>(Text))
		{
			if (!Look)
			{
				Look = &Designed.Add(Plain);
				Look->TextColour = Plain->GetColorAndOpacity();
			}
			Plain->SetColorAndOpacity(bSelected ? FSlateColor(TextColour) : Look->TextColour);
		}
	}

	bTinted = bSelected;
	TintedColour = Colour;
	TintedTextColour = TextColour;
}

void FRammsSelectionTint::Reset(UUserWidget* Root)
{
	if (bTinted)
	{
		Apply(Root, false, FLinearColor::White, FLinearColor::White);
	}
	Designed.Reset();
}
