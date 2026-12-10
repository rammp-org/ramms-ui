#include "UI/RammsDetectionWorldLabels.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsGuidanceZones.h"
#include "RammsSettingsSubsystem.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "UI/RammsUIStyle.h"

namespace RammsDetectionWorldLabels
{
	/** One label worked out but not yet drawn, so the set can be ordered first. */
	struct FPendingLabel
	{
		FString		 Text;
		FVector2D	 PlatePosition = FVector2D::ZeroVector;
		FVector2D	 PlateSize = FVector2D::ZeroVector;
		FVector2D	 TextSize = FVector2D::ZeroVector;
		FLinearColor PlateColour = FLinearColor::White;
		double		 DistanceSquared = 0.0;
		TWeakObjectPtr<ARammsDetectionWorldMarker> Marker;
		/** Where the label's box is on screen: the middle of the pill's bottom edge, unmoved. */
		FVector2D	 Anchor = FVector2D::ZeroVector;
		bool		 bSelected = false;
		/** A guidance zone's label: placed after the selected object's, before the rest. */
		bool		 bZone = false;
		/** Where it was put last time is kept under this (Places). */
		FString		 PlaceKey;
		/** How far the label is drawn from its place above its box (spreading). */
		FVector2D	 Offset = FVector2D::ZeroVector;
	};

	/**
	 * The places a label of this size may be moved to, nearest first: straight above its box, up a
	 * label's height at a time, and half or all of its width to either side; one step down, beside
	 * its box, last. Up before sideways at the same distance, so a column of labels stacks before it
	 * spreads.
	 */
	static TArray<FVector2D> SpreadCandidates(const FVector2D& PlateSize, float Spacing, int32 Steps)
	{
		TArray<FVector2D> Candidates;
		const float		  StepY = PlateSize.Y + Spacing;
		const float		  Sides[] = { 0.0f, PlateSize.X * 0.5f + Spacing, PlateSize.X + Spacing };
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			for (const float Side : Sides)
			{
				Candidates.Add(FVector2D(Side, -Step * StepY));
				if (Side > 0.0f)
				{
					Candidates.Add(FVector2D(-Side, -Step * StepY));
				}
			}
		}
		Candidates.StableSort([](const FVector2D& A, const FVector2D& B) { return A.SizeSquared() < B.SizeSquared(); });
		Candidates.Add(FVector2D(PlateSize.X + Spacing, StepY));
		Candidates.Add(FVector2D(-PlateSize.X - Spacing, StepY));
		return Candidates;
	}

	/** How much of the box Min-Max lies over Rect grown by Pad on every side. */
	static double OverlapArea(const FVector2D& Min, const FVector2D& Max, const FSlateRect& Rect, float Pad)
	{
		const double Width = FMath::Min<double>(Max.X, Rect.Right + Pad) - FMath::Max<double>(Min.X, Rect.Left - Pad);
		const double Height = FMath::Min<double>(Max.Y, Rect.Bottom + Pad) - FMath::Max<double>(Min.Y, Rect.Top - Pad);
		return Width > 0.0 && Height > 0.0 ? Width * Height : 0.0;
	}
} // namespace RammsDetectionWorldLabels

URammsDetectionWorldLabels::URammsDetectionWorldLabels()
{
	// SelfHitTestInvisible: labels are something to read, never something to press, and this layer
	// sits over URammsWorldTapLayer -- taking a press here would stop every world tap.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	// A capsule, the shape the 2D POIs use. HalfHeightRadius lets the brush round itself to
	// whatever the text turns out to be, so changing the font size cannot leave the corners wrong.
	PlateBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	PlateBrush.OutlineSettings.RoundingType = ESlateBrushRoundingType::HalfHeightRadius;
}

void URammsDetectionWorldLabels::NativeConstruct()
{
	Super::NativeConstruct();
	// The operator's "box labels" setting, for a HUD built after the settings were applied.
	if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->ApplyTo(this);
	}
}

TSharedRef<SWidget> URammsDetectionWorldLabels::RebuildWidget()
{
	// A root of its own, so this widget has geometry. A UUserWidget with an empty tree paints
	// nothing and is culled before NativePaint is ever called -- it looks exactly like a drawing
	// bug, which is how the first version of this layer appeared to do nothing at all.
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("LabelCanvas"));
		if (Root)
		{
			Root->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
			WidgetTree->RootWidget = Root;
		}
	}
	return Super::RebuildWidget();
}

void URammsDetectionWorldLabels::EnsureLabelFont() const
{
	// Keyed on the style as well as the size. URammsBaseWidget resolves Style from the theme in
	// NativeConstruct and SetStyle can replace it later, so a first paint with no style would
	// otherwise pin the engine fallback typeface for good and ignore every theme change after it.
	if (CachedFontSize == LabelFontSize && CachedStyle == Style)
	{
		return;
	}
	CachedStyle = Style;

	// The theme's typeface at THIS widget's size. Taking the style's font whole, as the camera
	// overlay does, would also take its size -- and a size chosen for labels drawn inside a camera
	// image is not one that can be read across the whole view.
	if (Style && Style->Typography.Body.HasValidFont())
	{
		CachedLabelFont = Style->Typography.Body;
	}
	else
	{
		CachedLabelFont = FCoreStyle::GetDefaultFontStyle("Bold", LabelFontSize);
	}
	CachedLabelFont.Size = LabelFontSize;
	CachedFontSize = LabelFontSize;
}

int32 URammsDetectionWorldLabels::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Result = Super::NativePaint(
		Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	DrawnLabels.Reset();
	const double Now = FPlatformTime::Seconds();
	const double PreviousPaint = LastPaintSeconds;
	LastPaintSeconds = Now;

	UWorld*			   World = GetWorld();
	APlayerController* Controller = GetOwningPlayer();
	if (!Controller && World)
	{
		// A widget created without an owning player still has a world with one in it.
		Controller = UGameplayStatics::GetPlayerController(World, 0);
	}
	if (!bShowLabels || !World || !Controller || !FSlateApplication::IsInitialized())
	{
		return Result;
	}

	FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
	if (!Renderer)
	{
		return Result;
	}

	EnsureLabelFont();
	const TSharedRef<FSlateFontMeasure> FontMeasure = Renderer->GetFontMeasureService();
	const FVector2D						LocalSize = AllottedGeometry.GetLocalSize();

	FVector CameraLocation = FVector::ZeroVector;
	if (const APlayerCameraManager* Camera = Controller->PlayerCameraManager)
	{
		CameraLocation = Camera->GetCameraLocation();
	}

	TArray<RammsDetectionWorldLabels::FPendingLabel> Pending;

	// The markers' own registry, not an actor iteration: this runs in NativePaint, which can run
	// more than once a frame, and iterating actors would walk every actor in every loaded level --
	// tens of thousands on a generated street map -- to find a handful of markers.
	for (const TWeakObjectPtr<ARammsDetectionWorldMarker>& Entry : ARammsDetectionWorldMarker::GetLiveMarkers())
	{
		const ARammsDetectionWorldMarker* Marker = Entry.Get();
		// The registry spans worlds: an editor world's markers must not be labelled over PIE's.
		if (!IsValid(Marker) || Marker->GetWorld() != World)
		{
			continue;
		}

		const FVector Anchor = Marker->GetLabelAnchorLocation();
		const double  DistanceSquared = FVector::DistSquared(Anchor, CameraLocation);
		if (MaxLabelDistance > 0.0f && DistanceSquared > static_cast<double>(MaxLabelDistance) * MaxLabelDistance)
		{
			continue;
		}

		// ProjectWorldLocationToWidgetPosition, not ProjectWorldToScreen: it divides by the
		// viewport's DPI scale, so the result is already in the slate units a full-screen widget
		// is laid out in. The raw pixel position is a different space -- here the two differ by
		// 1.9x -- and mixing them puts every label off the side of the screen, where the cull
		// below silently eats it and the layer looks like it is simply not drawing.
		//
		// False when the anchor is behind the camera, which is the case that would otherwise put a
		// label on the opposite side of the screen from the thing it names.
		FVector2D LocalPosition = FVector2D::ZeroVector;
		if (!UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Controller, Anchor, LocalPosition, false))
		{
			continue;
		}

		FString Text = Marker->GetLabelText();
		if (Text.IsEmpty())
		{
			continue;
		}
		if (bUppercaseLabels)
		{
			Text = Text.ToUpper();
		}
		// The age joins AFTER the upper-casing, or "120s" becomes "120S" and the unit reads as
		// part of the number.
		const FString Age = Marker->GetAgeText();
		if (!Age.IsEmpty())
		{
			Text += TEXT("  ") + Age;
		}

		const FVector2D TextSize = FontMeasure->Measure(Text, CachedLabelFont);
		const FVector2D PlateSize(TextSize.X + LabelPadding.X * 2.0f, TextSize.Y + LabelPadding.Y * 2.0f);

		// Centred on the marker and sitting above it. A 2D POI anchors to the left edge of its
		// box; a 3D box projects to an irregular shape with no left edge, so the centre of the top
		// is the honest equivalent.
		const FVector2D PlatePosition(LocalPosition.X - PlateSize.X * 0.5f, LocalPosition.Y - PlateSize.Y);

		// Cull off-screen labels rather than hand Slate elements it will clip anyway. Only when
		// the size is known: a zero-sized geometry would otherwise cull every label and look like
		// the layer is broken rather than unsized.
		if (LocalSize.X > 0.0f && LocalSize.Y > 0.0f
			&& (PlatePosition.X + PlateSize.X < 0.0f || PlatePosition.X > LocalSize.X
				|| PlatePosition.Y + PlateSize.Y < 0.0f || PlatePosition.Y > LocalSize.Y))
		{
			continue;
		}

		// The pill takes the marker's colour and fades with its age; the ink does not, so an old
		// label recedes without becoming the hardest one to read.
		FLinearColor PlateColour = Marker->GetLabelColour();
		PlateColour.A = FMath::Lerp(1.0f, FMath::Clamp(StaleLabelOpacity, 0.0f, 1.0f), Marker->GetStaleness());

		RammsDetectionWorldLabels::FPendingLabel& Label = Pending.AddDefaulted_GetRef();
		Label.Text = MoveTemp(Text);
		Label.PlatePosition = PlatePosition;
		Label.PlateSize = PlateSize;
		Label.TextSize = TextSize;
		Label.PlateColour = PlateColour;
		Label.DistanceSquared = DistanceSquared;
		Label.Marker = const_cast<ARammsDetectionWorldMarker*>(Marker);
		Label.Anchor = LocalPosition;
		Label.bSelected = Marker->GetDetection().bSelected;
		Label.PlaceKey = FString::Printf(TEXT("marker:%u"), Marker->GetUniqueID());
	}

	// The guidance zones' labels, in the zone's colour, spread with the boxes' labels. They select nothing.
	for (const TWeakObjectPtr<ARammsGuidanceZones>& Entry : ARammsGuidanceZones::GetLive())
	{
		const ARammsGuidanceZones* Zones = Entry.Get();
		if (!IsValid(Zones) || Zones->GetWorld() != World)
		{
			continue;
		}
		TArray<FRammsGuidanceZoneLabel> ZoneLabels;
		Zones->GetLabels(ZoneLabels);
		for (FRammsGuidanceZoneLabel& ZoneLabel : ZoneLabels)
		{
			FVector2D LocalPosition = FVector2D::ZeroVector;
			if (!UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Controller, ZoneLabel.WorldLocation, LocalPosition, false))
			{
				continue;
			}
			FString Text = bUppercaseLabels ? ZoneLabel.Text.ToUpper() : ZoneLabel.Text;
			const FVector2D TextSize = FontMeasure->Measure(Text, CachedLabelFont);
			const FVector2D PlateSize(TextSize.X + LabelPadding.X * 2.0f, TextSize.Y + LabelPadding.Y * 2.0f);
			const FVector2D PlatePosition(LocalPosition.X - PlateSize.X * 0.5f, LocalPosition.Y - PlateSize.Y);
			if (LocalSize.X > 0.0f && LocalSize.Y > 0.0f
				&& (PlatePosition.X + PlateSize.X < 0.0f || PlatePosition.X > LocalSize.X
					|| PlatePosition.Y + PlateSize.Y < 0.0f || PlatePosition.Y > LocalSize.Y))
			{
				continue;
			}
			RammsDetectionWorldLabels::FPendingLabel& Label = Pending.AddDefaulted_GetRef();
			Label.Text = MoveTemp(Text);
			Label.PlatePosition = PlatePosition;
			Label.PlateSize = PlateSize;
			Label.TextSize = TextSize;
			Label.PlateColour = ZoneLabel.Colour;
			Label.DistanceSquared = FVector::DistSquared(ZoneLabel.WorldLocation, CameraLocation);
			Label.Anchor = LocalPosition;
			Label.bZone = true;
			Label.PlaceKey = ZoneLabel.Key;
		}
	}

	// ── Spreading ──
	// Each label in turn takes the first place that covers no label placed before it: the selected
	// object's first, so it stays over its box, then nearest first, as the nearer label is the one
	// in front. Where every place is covered, the one covered least. The place is the target; the
	// label glides to it, so labels slide aside rather than jump as the view turns.
	{
		const float Dt = PreviousPaint > 0.0 ? static_cast<float>(FMath::Clamp(Now - PreviousPaint, 0.0, 0.25)) : 0.0f;
		const float Glide = LabelGlideRate <= 0.0f ? 1.0f : 1.0f - FMath::Exp(-LabelGlideRate * Dt);

		TArray<int32> Order;
		Order.Reserve(Pending.Num());
		for (int32 Index = 0; Index < Pending.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Order.StableSort([&Pending](int32 A, int32 B) {
			if (Pending[A].bSelected != Pending[B].bSelected)
			{
				return Pending[A].bSelected;
			}
			if (Pending[A].bZone != Pending[B].bZone)
			{
				return Pending[A].bZone;
			}
			return Pending[A].DistanceSquared < Pending[B].DistanceSquared;
		});

		TArray<FSlateRect> Placed;
		Placed.Reserve(Pending.Num());
		for (const int32 Index : Order)
		{
			RammsDetectionWorldLabels::FPendingLabel& Label = Pending[Index];
			FVector2D								  Target = FVector2D::ZeroVector;
			int32									  Chosen = 0;
			FLabelPlace*							  Known = Places.Find(Label.PlaceKey);

			if (bSpreadLabels)
			{
				const TArray<FVector2D> Candidates =
					RammsDetectionWorldLabels::SpreadCandidates(Label.PlateSize, LabelSpacing, MaxSpreadSteps);
				const auto Cost = [&](const FVector2D& Offset) {
					const FVector2D Min = Label.PlatePosition + Offset;
					// Moved up off the top of the view: no place at all.
					if (Offset.Y < 0.0f && Min.Y < 0.0f)
					{
						return TNumericLimits<double>::Max();
					}
					// Off the sides or the bottom of the view counts as covered, so a label moves on
					// screen rather than off it.
					const FVector2D Max = Min + Label.PlateSize;
					double			Area = 0.0;
					if (LocalSize.X > 0.0f && LocalSize.Y > 0.0f && Offset != FVector2D::ZeroVector)
					{
						const double Inside = FMath::Max(0.0, FMath::Min<double>(Max.X, LocalSize.X) - FMath::Max<double>(Min.X, 0.0))
							* FMath::Max(0.0, FMath::Min<double>(Max.Y, LocalSize.Y) - FMath::Max<double>(Min.Y, 0.0));
						Area += Label.PlateSize.X * Label.PlateSize.Y - Inside;
					}
					for (const FSlateRect& Other : Placed)
					{
						Area += RammsDetectionWorldLabels::OverlapArea(Min, Min + Label.PlateSize, Other, LabelSpacing);
					}
					return Area;
				};

				// Clear: covered by less than a square unit, so labels stacked exactly a spacing apart
				// are not taken for touching through rounding.
				constexpr double ClearArea = 1.0;
				int32			 FirstClear = INDEX_NONE;
				int32			 Least = 0;
				double			 LeastCost = TNumericLimits<double>::Max();
				for (int32 Candidate = 0; Candidate < Candidates.Num(); ++Candidate)
				{
					const double CandidateCost = Cost(Candidates[Candidate]);
					if (CandidateCost < ClearArea && FirstClear == INDEX_NONE)
					{
						FirstClear = Candidate;
					}
					if (CandidateCost < LeastCost)
					{
						LeastCost = CandidateCost;
						Least = Candidate;
					}
				}
				// Back over its box whenever that is clear; otherwise where it was while that is still
				// clear, so two labels on the edge of touching do not trade places every frame.
				// The place it had is matched by where it is, not by its index: a label's width changes
				// with its age text, and the candidates' order with it.
				int32 Kept = INDEX_NONE;
				if (Known)
				{
					double Nearest = TNumericLimits<double>::Max();
					for (int32 Candidate = 0; Candidate < Candidates.Num(); ++Candidate)
					{
						const double Distance = FVector2D::DistSquared(Candidates[Candidate], Known->Target);
						if (Distance < Nearest)
						{
							Nearest = Distance;
							Kept = Candidate;
						}
					}
				}
				if (FirstClear == 0)
				{
					Chosen = 0;
				}
				else if (Kept != INDEX_NONE && Cost(Candidates[Kept]) < ClearArea)
				{
					Chosen = Kept;
				}
				else
				{
					Chosen = FirstClear != INDEX_NONE ? FirstClear : Least;
				}
				Target = Candidates[Chosen];
			}

			const FVector2D TargetMin = Label.PlatePosition + Target;
			Placed.Add(FSlateRect(TargetMin, TargetMin + Label.PlateSize));

			if (!Known)
			{
				// A label that has just appeared starts where it belongs rather than gliding in.
				Known = &Places.Add(Label.PlaceKey);
				Known->Offset = Target;
			}
			else
			{
				Known->Offset = FMath::Lerp(Known->Offset, Target, Glide);
			}
			Known->Target = Target;
			Known->LastSeen = Now;
			Label.Offset = Known->Offset;
		}

		// Forget the labels not drawn this time (gone, culled or hidden): one that comes back is placed afresh.
		for (auto It = Places.CreateIterator(); It; ++It)
		{
			if (It.Value().LastSeen != Now)
			{
				It.RemoveCurrent();
			}
		}
	}

	// Furthest first, so the nearest label is drawn last and lands on top of the ones behind it.
	// Slate has no depth here -- paint order is the only ordering there is -- and TActorIterator
	// hands actors over in whatever order the level holds them, which is why a far object's name
	// could cover a near one's and look like a bug in the projection rather than in the sequence.
	// The selected object's label is drawn last of all, on top wherever it is.
	Pending.Sort([](const RammsDetectionWorldLabels::FPendingLabel&	 A,
					 const RammsDetectionWorldLabels::FPendingLabel& B) {
		if (A.bSelected != B.bSelected)
		{
			return !A.bSelected;
		}
		return A.DistanceSquared > B.DistanceSquared;
	});

	int32 Layer = LayerId;
	for (const RammsDetectionWorldLabels::FPendingLabel& Label : Pending)
	{
		const FVector2D Plate = Label.PlatePosition + Label.Offset;

		// A label moved off its box: a line from the box to the label's bottom edge, under the pill.
		if (LeaderThickness > 0.0f && Label.Offset.Size() > LeaderMinOffset)
		{
			const float		Round = Label.PlateSize.Y * 0.5f;
			const FVector2D End(FMath::Clamp(Label.Anchor.X, Plate.X + Round, Plate.X + FMath::Max(Label.PlateSize.X - Round, Round)),
				Plate.Y + Label.PlateSize.Y);
			TArray<FVector2f> Points;
			Points.Add(FVector2f(Label.Anchor));
			Points.Add(FVector2f(End));
			FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), Points,
				ESlateDrawEffect::None, Label.PlateColour, true, LeaderThickness);
			const float Dot = LeaderThickness * 3.0f;
			FSlateDrawElement::MakeBox(OutDrawElements, Layer,
				AllottedGeometry.ToPaintGeometry(FVector2D(Dot, Dot), FSlateLayoutTransform(Label.Anchor - FVector2D(Dot, Dot) * 0.5f)),
				&PlateBrush, ESlateDrawEffect::None, Label.PlateColour);
		}

		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(Label.PlateSize, FSlateLayoutTransform(Plate)),
			&PlateBrush, ESlateDrawEffect::None, Label.PlateColour);

		FSlateDrawElement::MakeText(OutDrawElements, Layer + 1,
			AllottedGeometry.ToPaintGeometry(
				Label.TextSize, FSlateLayoutTransform(Plate + LabelPadding)),
			Label.Text, CachedLabelFont, ESlateDrawEffect::None, LabelTextColour);

		// A pair of layers each, so a nearer pill covers the text of the one behind it rather
		// than interleaving with it.
		Layer += 2;

		// Where it landed, for FindLabelMarkerAt: a little larger, for a finger.
		const FVector2D Pad(LabelTapPadding, LabelTapPadding);
		FDrawnLabel&	Drawn = DrawnLabels.AddDefaulted_GetRef();
		Drawn.Rect = FSlateRect::FromPointAndExtent(AllottedGeometry.LocalToAbsolute(Plate - Pad),
			AllottedGeometry.LocalToAbsolute(Plate + Label.PlateSize + Pad) - AllottedGeometry.LocalToAbsolute(Plate - Pad));
		Drawn.Marker = Label.Marker;
	}

	return FMath::Max(Result, Layer);
}

ARammsDetectionWorldMarker* URammsDetectionWorldLabels::FindLabelMarkerAt(FVector2D AbsolutePosition) const
{
	// Only what is on screen now: a paint more than a moment old is from before the layer was hidden
	// or the labels were turned off, and its labels are no longer there to press.
	if (!bShowLabels || !IsVisible() || LastPaintSeconds < 0.0 || FPlatformTime::Seconds() - LastPaintSeconds > 0.25)
	{
		return nullptr;
	}
	// The nearest label is drawn last, on top: the one a finger on an overlap is on.
	for (int32 Index = DrawnLabels.Num() - 1; Index >= 0; --Index)
	{
		if (DrawnLabels[Index].Rect.ContainsPoint(AbsolutePosition))
		{
			if (ARammsDetectionWorldMarker* Marker = DrawnLabels[Index].Marker.Get())
			{
				return Marker;
			}
		}
	}
	return nullptr;
}
