// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UI/RammsBaseWidget.h"
#include "RammsDetectionTypes.h"
#include "UI/RammsDetectionMarker.h"
#include "Fonts/SlateFontInfo.h"
#include "UObject/ObjectKey.h"
#include "RammsBoundingBoxOverlay.generated.h"

class UCanvasPanel;
class URammsCameraWidget;

/**
 * How to assign colors to boxes that don't have a custom color.
 */
UENUM(BlueprintType)
enum class ERammsBBoxColorMode : uint8
{
	/** Hash the label text to pick a consistent color per class */
	LabelHash,
	/** Use a single default color for all boxes */
	Uniform,
	/** Cycle through a palette by box index */
	Palette
};

/**
 * Standalone overlay widget that draws 2D bounding boxes via NativePaint.
 *
 * Place this on top of any image (e.g., inside an Overlay panel, or hosted
 * by URammsCameraWidget). Feed it detections via SetDetections() or
 * auto-subscribe to the subsystem event bus.
 *
 * All box coordinates are normalized 0-1 relative to the overlay area.
 */
UCLASS(BlueprintType, Blueprintable, meta = (DisplayName = "Bounding Box Overlay"))
class RAMMSUI_API URammsBoundingBoxOverlay : public URammsBaseWidget
{
	GENERATED_BODY()

public:
	// ── Configuration ───────────────────────────────────────────

	/** Draw the built-in boxes, labels and centroids. Turn off when a Blueprint subclass draws its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	bool bDrawBoxes = true;

	/** When true, LineThickness overrides the style's BoundingBoxLineThickness */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	bool bOverrideLineThickness = false;

	/** Line thickness for box outlines (in pixels) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (ClampMin = "0.5", ClampMax = "10.0", EditCondition = "bOverrideLineThickness"))
	float LineThickness = 2.0f;

	/** Show label text above each box */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	bool bShowLabels = true;

	/** Show confidence value next to the label */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (EditCondition = "bShowLabels"))
	bool bShowConfidence = true;

	/** Show centroid dot */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	bool bShowCentroid = false;

	/** Label font size */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (ClampMin = "6", ClampMax = "32"))
	int32 LabelFontSize = 12;

	/** Color assignment mode for boxes without a custom color */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	ERammsBBoxColorMode ColorMode = ERammsBBoxColorMode::LabelHash;

	/** Default color when ColorMode is Uniform, or fallback */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	FLinearColor DefaultBoxColor = FLinearColor(1.0f, 1.0f, 0.0f, 1.0f);

	/** Color palette for Palette mode (cycles through these) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (EditCondition = "ColorMode == ERammsBBoxColorMode::Palette"))
	TArray<FLinearColor> ColorPalette;

	/**
	 * The selected detection's box (SetSelectedDetectionID: the bridge's selected_instance_id): drawn
	 * in this colour, SelectedLineScale times as thick, and every other box at UnselectedBoxOpacity.
	 * The selected 3D box's colour (ARammsDetectionWorldMarker::SelectedColour).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance")
	FLinearColor SelectedBoxColor = FLinearColor(FColor(255, 206, 64));

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance", meta = (ClampMin = "1", ClampMax = "4"))
	float SelectedLineScale = 2.0f;

	/** Opacity of the other boxes while the selected one is shown; 1 does not dim them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance", meta = (ClampMin = "0", ClampMax = "1"))
	float UnselectedBoxOpacity = 0.5f;

	/** Label text background opacity */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LabelBackgroundOpacity = 0.7f;

	/** Centroid dot radius in pixels */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Appearance",
		meta = (ClampMin = "1.0", ClampMax = "10.0"))
	float CentroidRadius = 3.0f;

	// ── Subsystem Auto-Subscribe ────────────────────────────────

	/** If set, auto-subscribe to subsystem detections matching this source tag */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Source")
	FName SourceTagFilter;

	/** Whether to auto-subscribe to subsystem detection events */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Source")
	bool bAutoSubscribe = false;

	/**
	 * Detection display lifetime in seconds. When > 0, detections auto-clear
	 * after this duration since the last SetDetections call. 0 = no auto-clear.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Source",
		meta = (ClampMin = "0.0", ClampMax = "60.0"))
	float DetectionLifetime = 0.0f;

	// ── Split View ──────────────────────────────────────────────

	/**
	 * Number of equal-width panes to duplicate detections across (1 = normal,
	 * 2 = side-by-side). Boxes are drawn identically in each pane with
	 * coordinates mapped to the pane's local space.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Layout",
		meta = (ClampMin = "1", ClampMax = "4"))
	int32 PaneCount = 1;

	/** Gap in pixels between panes when PaneCount > 1 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Layout",
		meta = (ClampMin = "0.0", ClampMax = "20.0"))
	float PaneGap = 2.0f;

	/**
	 * Stack panes top to bottom instead of left to right. The camera widget sets this to match
	 * its side-by-side layout, which stacks the images vertically when the widget is wider than tall.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Layout")
	bool bVerticalPanes = false;

	// ── Markers ─────────────────────────────────────────────────

	/**
	 * Widget placed on each detection, for example a tappable outline with the object's label
	 * (a Blueprint subclass of Ramms Detection Marker). None = no markers. Each object keeps
	 * its marker from one update to the next (by its ID), and markers follow the overlay's size.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Markers")
	TSubclassOf<URammsDetectionMarker> MarkerWidgetClass;

	/** Box: a marker fills its detection's box. Centroid: it keeps its own size, centred on the detection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Markers")
	ERammsDetectionMarkerPlacement MarkerPlacement = ERammsDetectionMarkerPlacement::Box;

	/** The pane markers sit on in side-by-side view (0 = the first image). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounding Box|Markers", meta = (ClampMin = "0", ClampMax = "3"))
	int32 MarkerPane = 0;

	/** Give the markers the stream of the camera they're on, which a tap sends (set by URammsCameraWidget). */
	UFUNCTION(BlueprintCallable, Category = "Bounding Box|Markers")
	void SetMarkerStreamID(const FString& InStreamID);

	UFUNCTION(BlueprintPure, Category = "Bounding Box|Markers")
	const FString& GetMarkerStreamID() const { return MarkerStreamID; }

	/**
	 * Mark one detection as selected (its marker's bSelected; its drawn box in SelectedBoxColor); None
	 * for none. URammsCameraWidget sets it from each bridge push's selected_instance_id.
	 */
	UFUNCTION(BlueprintCallable, Category = "Bounding Box|Markers")
	void SetSelectedDetectionID(FName InID);

	UFUNCTION(BlueprintPure, Category = "Bounding Box|Markers")
	FName GetSelectedDetectionID() const { return SelectedDetectionID; }

	// ── API ─────────────────────────────────────────────────────

	/**
	 * Set the bounding boxes to display. Replaces any existing boxes.
	 * @param InBoxes - Array of bounding boxes in normalized 0-1 coordinates
	 */
	UFUNCTION(BlueprintCallable, Category = "Bounding Box")
	void SetDetections(const TArray<FRammsBoundingBox>& InBoxes);

	/** Clear all displayed bounding boxes */
	UFUNCTION(BlueprintCallable, Category = "Bounding Box")
	void ClearDetections();

	/** Get the current bounding boxes */
	UFUNCTION(BlueprintPure, Category = "Bounding Box")
	const TArray<FRammsBoundingBox>& GetDetections() const { return Boxes; }

	/** Get the number of displayed boxes */
	UFUNCTION(BlueprintPure, Category = "Bounding Box")
	int32 GetBoxCount() const { return Boxes.Num(); }

	/**
	 * Map a normalized (0-1) image point to this overlay's local space, for placing child
	 * widgets on the image. Pane picks the image in side-by-side view (0 = first).
	 * Uses the last layout, so it returns zero before the overlay has been drawn once.
	 */
	UFUNCTION(BlueprintPure, Category = "Bounding Box")
	FVector2D NormalizedToLocal(FVector2D NormalizedPoint, int32 Pane = 0) const;

	/** One pane's offset and size within an overlay of FullSize (PaneCount, PaneGap, bVerticalPanes). */
	void GetPaneRect(int32 Pane, const FVector2D& FullSize, FVector2D& OutOffset, FVector2D& OutSize) const;

	/**
	 * The pixel of the camera's current frame under a point on screen: the inverse of how detections
	 * are placed (NormalizedToLocal), times the frame's size. ScreenPosition is in Slate's absolute
	 * (desktop) space, as a pointer event's GetScreenSpacePosition gives it. The image fills the
	 * pane stretched, with any letterbox bars outside the overlay, so the mapping is exact.
	 *
	 * OutPixel is clamped to the frame ([0, width] x [0, height]): a marker can hang over the image's
	 * edge, and a tap there means the nearest edge. False, with nothing set, before the overlay has a
	 * camera (SetSourceCamera) with a frame, or before it has been laid out.
	 */
	UFUNCTION(BlueprintCallable, Category = "Bounding Box")
	bool ScreenToImagePixel(FVector2D ScreenPosition, int32 Pane, FVector2D& OutPixel, FIntPoint& OutImageSize) const;

	/**
	 * The first half of ScreenToImagePixel: a point on screen as normalized (0-1) coordinates of a
	 * pane's image, unclamped, through the layout as it is now. False before the overlay is laid out.
	 */
	bool ScreenToPaneNormalized(FVector2D ScreenPosition, int32 Pane, FVector2D& OutNormalized) const;

	/** The second half: a normalized image point, clamped to 0-1, in pixels of the camera's current frame. */
	bool NormalizedToImagePixel(FVector2D Normalized, FVector2D& OutPixel, FIntPoint& OutImageSize) const;

	/** The camera this overlay is drawn over, whose frame size ScreenToImagePixel uses (set by URammsCameraWidget). */
	void SetSourceCamera(URammsCameraWidget* InCamera);

	/** Called whenever the detections change: set, cleared, or expired. Implement in a Blueprint subclass. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Bounding Box")
	void OnDetectionsChanged(const TArray<FRammsBoundingBox>& NewBoxes);

	// ── Delegates ───────────────────────────────────────────────

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBoxClicked, const FRammsBoundingBox&, Box);

	/** Fired when a bounding box is clicked (future: hit-test support) */
	UPROPERTY(BlueprintAssignable, Category = "Bounding Box|Events")
	FOnBoxClicked OnBoxClicked;

	/** Subscribe to subsystem detection events */
	void SubscribeToSubsystem();

	/** Unsubscribe from subsystem detection events */
	void UnsubscribeFromSubsystem();

protected:
	virtual void	 BuildWidgetTree() override;
	virtual void	 NativeConstruct() override;
	virtual void	 NativeDestruct() override;
	virtual void	 NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual void	 ApplyStyle_Implementation() override;
	virtual void	 ResetCachedWidgets() override;
	virtual UWidget* GetRootWidgetForValidation() override;

	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	/** Current bounding boxes */
	UPROPERTY(Transient)
	TArray<FRammsBoundingBox> Boxes;

	/** Time (game seconds) when detections were last set */
	double LastDetectionTime = 0.0;

	/** Whether subscribed to subsystem */
	bool bSubscribed = false;

	/** Holds the markers, above the drawn boxes (built by BuildWidgetTree; none in a Blueprint subclass with its own tree) */
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> MarkerLayer;

	/** One marker per detection, kept for the same ID across updates; spare markers without an ID are collapsed */
	UPROPERTY(Transient)
	TArray<TObjectPtr<URammsDetectionMarker>> Markers;

	/** The detections changed since the markers were last placed */
	bool bMarkersDirty = false;

	/** See SetMarkerStreamID */
	FString MarkerStreamID;

	/** See SetSourceCamera. Weak: the camera owns this overlay, not the other way round. */
	TWeakObjectPtr<URammsCameraWidget> SourceCamera;

	/** See SetSelectedDetectionID */
	FName SelectedDetectionID;

	/** What the markers were last placed for: when any of it changes, they are placed again */
	struct FMarkerLayoutKey
	{
		FVector2D					   Size = FVector2D::ZeroVector;
		int32						   PaneCount = 0;
		float						   PaneGap = 0.0f;
		bool						   bVerticalPanes = false;
		int32						   Pane = 0;
		ERammsDetectionMarkerPlacement Placement = ERammsDetectionMarkerPlacement::Box;
		FObjectKey					   MarkerClass;

		bool Matches(const FMarkerLayoutKey& Other) const
		{
			return Size.Equals(Other.Size, 0.5) && PaneCount == Other.PaneCount && FMath::IsNearlyEqual(PaneGap, Other.PaneGap)
				&& bVerticalPanes == Other.bVerticalPanes && Pane == Other.Pane && Placement == Other.Placement
				&& MarkerClass == Other.MarkerClass;
		}
	};
	FMarkerLayoutKey LastMarkerLayout;

	/** Give each detection a marker and place it (when the detections, the overlay's size, its panes or the marker settings changed) */
	void UpdateMarkers(const FVector2D& LocalSize);

	/** Subsystem detection handler */
	UFUNCTION()
	void HandleDetectionsReceived(FName SourceTag, const TArray<FRammsBoundingBox>& InBoxes);

	/** Subsystem clear handler */
	UFUNCTION()
	void HandleDetectionsCleared(FName SourceTag);

	/** Resolve the display color for a box */
	FLinearColor ResolveBoxColor(const FRammsBoundingBox& Box, int32 Index) const;

	/** ResolveBoxColor, or the selection's colours while the selected detection is shown. */
	FLinearColor ResolveDrawnBoxColor(const FRammsBoundingBox& Box, int32 Index) const;
	float		 GetDrawnLineThickness(const FRammsBoundingBox& Box) const;

	/** Whether the selected detection is among the boxes. */
	bool IsSelectedDetectionShown() const;

	/** IsSelectedDetectionShown, worked out once per paint. */
	mutable bool bPaintSelectionShown = false;

	/** Generate a color from a label string hash */
	static FLinearColor ColorFromLabelHash(const FText& Label);

	/** Draw a single axis-aligned rect box */
	void DrawRectBox(const FRammsBoundingBox& Box, int32 Index,
		const FGeometry& Geom, FSlateWindowElementList& OutDrawElements,
		int32 LayerId) const;

	/** Draw a single rotated rect box */
	void DrawRotatedRectBox(const FRammsBoundingBox& Box, int32 Index,
		const FGeometry& Geom, FSlateWindowElementList& OutDrawElements,
		int32 LayerId) const;

	/** Draw a polygon */
	void DrawPolygonBox(const FRammsBoundingBox& Box, int32 Index,
		const FGeometry& Geom, FSlateWindowElementList& OutDrawElements,
		int32 LayerId) const;

	/** Draw the label text above a box */
	void DrawLabel(const FRammsBoundingBox& Box, const FLinearColor& BoxColor,
		const FVector2D& LabelPos, const FGeometry& Geom,
		FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

	/** Draw a centroid dot */
	void DrawCentroid(const FVector2D& Center, const FLinearColor& BoxColor,
		const FGeometry& Geom, FSlateWindowElementList& OutDrawElements,
		int32 LayerId) const;

	/** Cached font for label drawing */
	mutable FSlateFontInfo CachedLabelFont;
	mutable int32		   CachedFontSize = 0;

	/** Reusable point buffer to avoid per-frame heap allocation in draw methods */
	mutable TArray<FVector2D> ScratchPoints;

	/** Ensure CachedLabelFont is up to date */
	void EnsureLabelFont() const;

	/** Resolve the effective line thickness (per-widget override > style > class default) */
	float GetEffectiveLineThickness() const;
};
