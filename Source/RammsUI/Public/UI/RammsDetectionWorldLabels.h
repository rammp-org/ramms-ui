// RammsDetectionWorldLabels.h
//
// Draws the 3D detection markers' labels as UI, in the same visual language as the 2D POIs.
//
// A world marker used to label itself with DrawDebugString: bare text, no background, tinted the
// marker's colour. Over a pale wall it read; over a bright or busy part of the scene it did not,
// and which one you got depended on where the object happened to be in frame.
//
// RAMMS_POI settled this for the camera's detections: an upper-case name on a filled capsule,
// large enough to read across the view. This draws the same thing for the markers in the world --
// same shape, same case, same size -- with one difference. The pill takes the MARKER's colour
// rather than the POIs' blue, because these markers encode where a position came from and which
// object is selected, and a label that threw that away would be consistent and less useful.
//
// Size is the part that actually matters, and the reason the first version of this was unreadable:
// this HUD lays out at roughly twice the viewport's pixel size, so the 12-unit font the camera
// overlay uses for its own labels renders about six pixels tall here. LabelFontSize is this
// widget's own, and the style asset supplies only the typeface.
//
// It has to be a widget. Text drawn from the marker is a debug draw: no background, no font
// control, and sized in pixels at a world position, so a pill drawn behind it in the world would
// scale with distance while the text did not. Labels belong in screen space with the rest of the
// UI, which is where this draws them.
//
// Separate from URammsWorldTapLayer on purpose. That one routes presses to anything implementing
// IRammsWorldTappable and knows nothing about detections; this one knows only about detections and
// takes no input itself. One full-screen widget doing both would be a worse name for either.
//
// A label is a way to select its object, as its box is: the tap layer asks FindLabelMarkerAt, before
// it traces the scene, whether a press landed on a label drawn here, and taps that label's marker.
//
// It also draws the guidance zones' labels (ARammsGuidanceZones), in the zone's colour, spread with
// the boxes' labels; those select nothing.
//
// Put it in the HUD above the tap layer and below the panels: it is SelfHitTestInvisible, so it
// never takes a press meant for the layer beneath it, and a panel that overlaps it still wins.

#pragma once

#include "CoreMinimal.h"
#include "UI/RammsBaseWidget.h"
#include "UI/RammsUIStyle.h"
#include "RammsDetectionWorldLabels.generated.h"

class ARammsDetectionWorldMarker;

UCLASS(meta = (DisplayName = "Ramms Detection World Labels"))
class RAMMSUI_API URammsDetectionWorldLabels : public URammsBaseWidget
{
	GENERATED_BODY()

public:
	URammsDetectionWorldLabels();

	/** Off draws nothing at all, leaving the markers' boxes unlabelled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection")
	bool bShowLabels = true;

	/**
	 * Text size, in Slate units, and the one knob that decides whether a label can be read.
	 *
	 * 22 rather than the camera overlay's 12 because this HUD lays out at roughly twice the
	 * viewport's pixel size: a 12-unit label renders about six pixels tall here, which is legible
	 * on a desk and not on a wheelchair. The 2D POIs settled on something close to this.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection", meta = (ClampMin = "1"))
	int32 LabelFontSize = 22;

	/** Upper case, as the 2D POIs are: short class names read as tags rather than as prose. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection")
	bool bUppercaseLabels = true;

	/**
	 * The ink on the pill. Near-black rather than white because the pill takes the MARKER's
	 * colour, and those are bright -- amber and green read as a highlighter with dark ink on them
	 * and wash out white.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection")
	FLinearColor LabelTextColour = FLinearColor(0.04f, 0.05f, 0.04f, 1.0f);

	/** Space around the text inside its pill: X each side, Y above and below. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection")
	FVector2D LabelPadding = FVector2D(11.0f, 3.0f);

	/**
	 * Pill opacity once a marker is fully stale. The pill fades rather than darkening: the ink
	 * stays the same, so an old label recedes without becoming unreadable -- and an old label is
	 * the one whose age you most want to read.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float StaleLabelOpacity = 0.45f;

	/**
	 * Hide labels on markers further than this from the camera, in Unreal units. Zero is no limit.
	 *
	 * A label is the same size at any distance, so a far-off cluster turns into a wall of
	 * overlapping plates that hides the scene they are describing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection", meta = (ClampMin = "0.0"))
	float MaxLabelDistance = 0.0f;

	/**
	 * Move labels that would cover one another apart. Each label is placed in turn -- the selected
	 * object's first, then the nearest -- in the nearest place that covers no label already placed
	 * and stays on screen: above its box, up a label's height at a time, half or all of its width to
	 * either side, or one step down beside its box; where every place is covered, the one covered
	 * least. A label moved off its box gets a line back to it. Off: every label sits straight above
	 * its box, overlapping as the boxes do.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading")
	bool bSpreadLabels = true;

	/** Space kept between two labels when they are spread (Slate units). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading", meta = (ClampMin = "0.0"))
	float LabelSpacing = 4.0f;

	/** How many label heights a label may be moved up, straight up or to one side, to find room. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading", meta = (ClampMin = "0", ClampMax = "8"))
	int32 MaxSpreadSteps = 3;

	/**
	 * How quickly a label glides to a new place, per second, so labels slide aside rather than jump
	 * as the view turns. Zero jumps.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading", meta = (ClampMin = "0.0"))
	float LabelGlideRate = 12.0f;

	/** The line from a moved label back to its box: thickness in Slate units, 0 for none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading", meta = (ClampMin = "0.0"))
	float LeaderThickness = 2.0f;

	/** A label moved further than this from its place above its box (Slate units) gets the line. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection|Spreading", meta = (ClampMin = "0.0"))
	float LeaderMinOffset = 6.0f;

	/** Room around a label that still counts as a press on it (Slate units), for a finger. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Detection", meta = (ClampMin = "0.0"))
	float LabelTapPadding = 8.0f;

	/**
	 * The marker whose label was drawn at this absolute (window) position in the last paint, the
	 * nearest one where labels overlap (the one drawn on top); null for none, or when the labels are
	 * not on screen. URammsWorldTapLayer taps it, so a label selects its object as its box does.
	 */
	ARammsDetectionWorldMarker* FindLabelMarkerAt(FVector2D AbsolutePosition) const;

protected:
	virtual void				NativeConstruct() override;
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual int32				NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
					  const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
					  const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	/** Style font when the asset has one, otherwise the engine's at LabelFontSize. */
	void EnsureLabelFont() const;

	mutable FSlateFontInfo				  CachedLabelFont;
	mutable int32						  CachedFontSize = -1;
	mutable TWeakObjectPtr<URammsUIStyle> CachedStyle;

	/** Rounded to a capsule by the brush itself, so the radius follows the text's height. */
	FSlateBrush PlateBrush;

	/** The labels the last paint drew, in absolute space and in paint order (the nearest last), and when. */
	struct FDrawnLabel
	{
		FSlateRect								 Rect;
		TWeakObjectPtr<ARammsDetectionWorldMarker> Marker;
	};
	mutable TArray<FDrawnLabel> DrawnLabels;
	mutable double				LastPaintSeconds = -1.0;

	/**
	 * Where each marker's label was put, kept between paints: the offset it is drawn at (gliding
	 * towards the place chosen), and the place chosen, which is kept while it stays clear so two
	 * labels on the edge of touching do not trade places every frame.
	 */
	struct FLabelPlace
	{
		FVector2D Offset = FVector2D::ZeroVector;
		FVector2D Target = FVector2D::ZeroVector;
		double	  LastSeen = 0.0;
	};
	/** By the label's key: a marker's, or a guidance zone's. */
	mutable TMap<FString, FLabelPlace> Places;
};
