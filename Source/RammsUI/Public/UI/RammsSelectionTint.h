// RammsSelectionTint.h
//
// Shows a widget as the selected object, in the selected colour, without the widget knowing about
// selection: used for the markers URammsBoundingBoxOverlay places on a camera image and the POIs
// URammsDetectionPOILayer places over the scene, whatever Blueprint they are, so the selected object
// looks the same on every surface as its 3D box and label (ARammsDetectionWorldMarker::SelectedColour,
// URammsDetectionWorldLabels: the colour as the fill, dark text on it).
//
// Over the widget's own tree:
//   - a button's outline (where it has one) and its fill (where it has one) take the colour;
//   - a filled border (a dot, a label's background) is filled with the colour;
//   - the text on a filled border with content (a label) is drawn in the text colour. A rich text
//     block is given a copy of its style set with every style in the text colour, so text in a
//     style of its own (RAMMS_POI's <body-sm-light>) changes too.
// Not selected, everything is put back as it was designed. The designed look is read the first
// time the widget is drawn as selected, so a widget that restyles itself later should Reset first.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"

class UDataTable;
class UUserWidget;
class UWidget;

class RAMMSUI_API FRammsSelectionTint
{
public:
	/** Draw Root as selected (in Colour, its labels' text in TextColour) or as designed. */
	void Apply(UUserWidget* Root, bool bSelected, const FLinearColor& Colour, const FLinearColor& TextColour);

	/** Forget the designed look (put back first): the next Apply reads it again. */
	void Reset(UUserWidget* Root);

	/** Whether the widget is drawn as selected now. */
	bool IsTinted() const { return bTinted; }

private:
	struct FDesigned
	{
		FButtonStyle			   ButtonStyle;
		FLinearColor			   ButtonBackground = FLinearColor::White;
		FLinearColor			   BorderColour = FLinearColor::White;
		TWeakObjectPtr<UDataTable> TextStyleSet;
		FSlateColor				   TextColour;
	};
	TMap<TWeakObjectPtr<UWidget>, FDesigned> Designed;
	bool									 bTinted = false;
	FLinearColor							 TintedColour = FLinearColor::Transparent;
	FLinearColor							 TintedTextColour = FLinearColor::Transparent;
};
