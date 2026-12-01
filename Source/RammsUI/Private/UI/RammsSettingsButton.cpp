// RammsSettingsButton.cpp

#include "UI/RammsSettingsButton.h"

#include "RammsSettingsSubsystem.h"
#include "RammsSettingsTheme.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SLeafWidget.h"

#define LOCTEXT_NAMESPACE "RammsSettingsButton"

/** Draws a gear or a cross as anti-aliased lines, scaled to its box. */
class SRammsSettingsIcon : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SRammsSettingsIcon)
		: _Shape(ERammsSettingsIconShape::Gear)
		, _Color(FLinearColor::White)
		, _LineWidth(0.095f)
		, _DesiredSize(40.0f)
	{
	}
	SLATE_ARGUMENT(ERammsSettingsIconShape, Shape)
	SLATE_ATTRIBUTE(FLinearColor, Color)
	SLATE_ARGUMENT(float, LineWidth)
	SLATE_ARGUMENT(float, DesiredSize)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Shape = InArgs._Shape;
		Color = InArgs._Color;
		LineWidth = InArgs._LineWidth;
		DesiredSize = InArgs._DesiredSize;
	}

	void SetShape(ERammsSettingsIconShape InShape)
	{
		Shape = InShape;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	void SetColor(const TAttribute<FLinearColor>& InColor)
	{
		Color = InColor;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	void SetLineWidth(float InWidth)
	{
		LineWidth = InWidth;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	void SetDesiredSize(float InSize)
	{
		DesiredSize = InSize;
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(DesiredSize, DesiredSize); }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const FVector2D Size = Geometry.GetLocalSize();
		const float		Side = FMath::Min(Size.X, Size.Y);
		if (Side <= 1.0f)
		{
			return LayerId;
		}
		const FVector2D Centre = Size * 0.5;
		const float		Thickness = FMath::Max(1.0f, Side * LineWidth);
		// Lines are stroked on their centre: keep the stroke inside the box.
		const float		   R = Side * 0.5f - Thickness * 0.5f;
		const FLinearColor Tint = Color.Get() * InWidgetStyle.GetColorAndOpacityTint();

		auto Stroke = [&](const TArray<FVector2D>& Points) {
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points,
				ESlateDrawEffect::None, Tint, true, Thickness);
		};

		if (Shape == ERammsSettingsIconShape::Close)
		{
			const float A = R * 0.62f;
			Stroke({ Centre + FVector2D(-A, -A), Centre + FVector2D(A, A) });
			Stroke({ Centre + FVector2D(A, -A), Centre + FVector2D(-A, A) });
			return LayerId;
		}

		// A gear: eight teeth on an outer radius, the gaps between them on a root radius, and a hub.
		// Each tooth's flanks lean in a little (narrower at the tip), which is what reads as a gear
		// rather than a cog-shaped star at small sizes.
		const int32		  Teeth = 8;
		const float		  Outer = R;
		const float		  Root = R * 0.76f;
		const float		  Pitch = 2.0f * PI / Teeth;
		const float		  TipHalf = Pitch * 0.2f;
		const float		  BaseHalf = Pitch * 0.27f;
		TArray<FVector2D> Outline;
		Outline.Reserve(Teeth * 12 + 1);
		auto At = [&](float Radius, float Angle) { return Centre + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius; };
		for (int32 T = 0; T < Teeth; ++T)
		{
			const float Mid = T * Pitch - PI * 0.5f;
			Outline.Add(At(Root, Mid - BaseHalf));
			Outline.Add(At(Outer, Mid - TipHalf));
			Outline.Add(At(Outer, Mid + TipHalf));
			Outline.Add(At(Root, Mid + BaseHalf));
			// The root between this tooth and the next, as an arc.
			const float From = Mid + BaseHalf;
			const float To = Mid + Pitch - BaseHalf;
			const int32 Steps = 3;
			for (int32 S = 1; S < Steps; ++S)
			{
				Outline.Add(At(Root, FMath::Lerp(From, To, static_cast<float>(S) / Steps)));
			}
		}
		const FVector2D First = Outline[0]; // a copy: Add may reallocate the array it reads from
		Outline.Add(First);
		Stroke(Outline);

		TArray<FVector2D> Hub;
		const float		  HubR = R * 0.3f;
		const int32		  HubSteps = 28;
		for (int32 S = 0; S <= HubSteps; ++S)
		{
			Hub.Add(At(HubR, 2.0f * PI * S / HubSteps));
		}
		Stroke(Hub);
		return LayerId;
	}

private:
	ERammsSettingsIconShape	 Shape = ERammsSettingsIconShape::Gear;
	TAttribute<FLinearColor> Color;
	float					 LineWidth = 0.095f;
	float					 DesiredSize = 40.0f;
};

// ── URammsSettingsIcon ──────────────────────────────────

TSharedRef<SWidget> URammsSettingsIcon::RebuildWidget()
{
	MyIcon = SNew(SRammsSettingsIcon).Shape(Shape).Color(Color).LineWidth(LineWidth).DesiredSize(IconSize);
	return MyIcon.ToSharedRef();
}

void URammsSettingsIcon::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	if (MyIcon.IsValid())
	{
		MyIcon->SetShape(Shape);
		MyIcon->SetColor(Color);
		MyIcon->SetLineWidth(LineWidth);
		MyIcon->SetDesiredSize(IconSize);
	}
}

void URammsSettingsIcon::SetColor(FLinearColor InColor)
{
	Color = InColor;
	if (MyIcon.IsValid())
	{
		MyIcon->SetColor(Color);
	}
}

void URammsSettingsIcon::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyIcon.Reset();
}

// ── URammsSettingsButton ────────────────────────────────

TSharedRef<SWidget> URammsSettingsButton::RebuildWidget()
{
	using namespace RammsSettingsTheme;
	ButtonStyle = FlatButton(FLinearColor::Transparent, IconHover(), IconPressed(), 999.0f);
	ButtonStyle.SetNormalPadding(HitPadding);
	ButtonStyle.SetPressedPadding(HitPadding);

	MyButton = SNew(SButton)
				   .ButtonStyle(&ButtonStyle)
				   // Down and up: pressed when the finger lands, clicked when it lifts over the gear, so a
				   // touchscreen finger's few pixels of drift do not cancel it (a precise tap would) and a
				   // finger that slides off still does not count.
				   .ClickMethod(EButtonClickMethod::DownAndUp)
				   .TouchMethod(EButtonTouchMethod::DownAndUp)
				   .IsFocusable(false)
				   .HAlign(HAlign_Center)
				   .VAlign(VAlign_Center)
				   .ToolTipText(LOCTEXT("Tooltip", "Settings"))
				   .OnClicked(FOnClicked::CreateUObject(this, &URammsSettingsButton::HandleClicked))
					   [SNew(SRammsSettingsIcon)
							   .Shape(ERammsSettingsIconShape::Gear)
							   .Color(IconColor)
							   .DesiredSize(IconSize)];
	return MyButton.ToSharedRef();
}

FReply URammsSettingsButton::HandleClicked()
{
	OnClicked.Broadcast();
	if (bOpensSettings && !IsDesignTime())
	{
		if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
		{
			Settings->ToggleSettings();
		}
	}
	return FReply::Handled();
}

void URammsSettingsButton::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyButton.Reset();
}

#if WITH_EDITOR
const FText URammsSettingsButton::GetPaletteCategory()
{
	return LOCTEXT("Palette", "RAMMS");
}
#endif

#undef LOCTEXT_NAMESPACE
