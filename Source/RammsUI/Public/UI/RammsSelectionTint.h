// RammsSelectionTint.h
//
// Shows a widget as the selected object, in the selected colour, without the widget knowing about
// selection: used for the markers URammsBoundingBoxOverlay places on a camera image and the POIs
// URammsDetectionPOILayer places over the scene, whatever Blueprint they are, so the selected object
// looks the same on every surface as its 3D box (ARammsDetectionWorldMarker's SelectedColour).
//
// Over the widget's own tree:
//   - a button's outline (where it has one) and its fill (where it has one) take the colour;
//   - a border with nothing in it (a dot, a swatch) is filled with the colour;
//   - a border with content (a label's background) keeps its fill and gets a ring of the colour,
//     so the text on it stays as readable as it was.
// Not selected, everything is put back as it was designed. The designed look is read the first
// time the widget is drawn as selected, so a widget that restyles itself later should Reset first.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"

class UUserWidget;
class UWidget;

class RAMMSUI_API FRammsSelectionTint
{
public:
	/** Draw Root as selected (in Colour, with label rings RingWidth wide) or as designed. */
	void Apply(UUserWidget* Root, bool bSelected, const FLinearColor& Colour, float RingWidth);

	/** Forget the designed look (put back first): the next Apply reads it again. */
	void Reset(UUserWidget* Root);

	/** Whether the widget is drawn as selected now. */
	bool IsTinted() const { return bTinted; }

private:
	struct FDesigned
	{
		bool		 bButton = false;
		FButtonStyle ButtonStyle;
		FLinearColor ButtonBackground = FLinearColor::White;
		FSlateBrush	 BorderBrush;
		FLinearColor BorderColour = FLinearColor::White;
	};
	TMap<TWeakObjectPtr<UWidget>, FDesigned> Designed;
	bool									 bTinted = false;
	FLinearColor							 TintedColour = FLinearColor::Transparent;
	float									 TintedRingWidth = -1.0f;
};
