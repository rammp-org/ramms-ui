// RammsSettingsTheme.h -- private
//
// The settings panel's look, taken from the HUD it sits on rather than from URammsUIStyle (RammpUI
// runs with no URammsUIStyle theme set; its HUD is styled by its own assets):
//   - Lexend, as RichTextDataTable_Default uses;
//   - the navy MUI_Panel gradient and large corner radius of RAMMS_StatusBar and RAMMS_Panel;
//   - the blue of RAMMS_Button (#4B6AB3) as the accent.
// Sizes are Slate units, which the game viewport's DPI scale (about 0.67 on a 720 px wide portrait
// screen) and the operator's interface size multiply.

#pragma once

#include "CoreMinimal.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"
#include "Materials/MaterialInterface.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"

namespace RammsSettingsTheme
{
	inline FLinearColor SRGB(uint8 R, uint8 G, uint8 B, float A = 1.0f)
	{
		FLinearColor C = FLinearColor(FColor(R, G, B));
		C.A = A;
		return C;
	}

	// ── Colours ───────────────────────────────────────────
	/** RAMMS_StatusBar / RAMMS_Panel's brush colour, opaque: the HUD and the engines' panels must not show through the text. */
	inline FLinearColor CardTint()
	{
		return FLinearColor(0.026973f, 0.040616f, 0.098958f, 1.0f);
	}
	inline FLinearColor Accent()
	{
		return SRGB(75, 106, 179);
	} // RAMMS_Button
	inline FLinearColor AccentHover()
	{
		return SRGB(96, 128, 204);
	}
	inline FLinearColor AccentPressed()
	{
		return SRGB(62, 89, 152);
	}
	inline FLinearColor TextPrimary()
	{
		return FLinearColor::White;
	}
	inline FLinearColor TextSecondary()
	{
		return SRGB(183, 192, 214);
	}
	inline FLinearColor TextMuted()
	{
		return SRGB(140, 150, 176);
	}
	inline FLinearColor SectionFill()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.06f);
	}
	inline FLinearColor Divider()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.09f);
	}
	inline FLinearColor ControlTrack()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.16f);
	}
	inline FLinearColor ControlTrackHover()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.22f);
	}
	// The Connections rows' dots, always beside words that say the same.
	inline FLinearColor StatusActive()
	{
		return SRGB(76, 194, 120);
	}
	inline FLinearColor StatusIdle()
	{
		return SRGB(232, 178, 64);
	}
	inline FLinearColor StatusError()
	{
		return SRGB(235, 87, 87);
	}
	inline FLinearColor StatusOff()
	{
		return SRGB(118, 128, 154);
	}
	// Quit: white text on it is 5:1 (WCAG AA).
	inline FLinearColor Danger()
	{
		return SRGB(200, 60, 60);
	}
	inline FLinearColor DangerHover()
	{
		return SRGB(220, 72, 72);
	}
	inline FLinearColor DangerPressed()
	{
		return SRGB(176, 50, 50);
	}
	inline FLinearColor ScrimColor()
	{
		return FLinearColor(0.0f, 0.0f, 0.02f, 0.5f);
	}
	inline FLinearColor IconHover()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.12f);
	}
	inline FLinearColor IconPressed()
	{
		return FLinearColor(1.0f, 1.0f, 1.0f, 0.2f);
	}

	// ── Sizes ─────────────────────────────────────────────
	constexpr float CardRadius = 44.0f;
	constexpr float SectionRadius = 28.0f;
	constexpr float ControlRadius = 22.0f;
	constexpr float CardMargin = 32.0f;
	constexpr float CardMaxWidth = 1160.0f;
	constexpr float TitleSize = 42.0f;
	constexpr float SectionTitleSize = 21.0f;
	constexpr float RowTitleSize = 29.0f;
	constexpr float RowDescriptionSize = 22.0f;
	constexpr float ControlTextSize = 24.0f;
	constexpr float ValueTextSize = 26.0f;
	constexpr float SwitchWidth = 92.0f;
	constexpr float SwitchHeight = 52.0f;
	constexpr float SwitchKnob = 42.0f;
	constexpr float SegmentHeight = 68.0f;
	constexpr float SliderThumb = 40.0f;
	constexpr float SliderTrack = 10.0f;
	/** Ease-out time for the panel and the controls' own movement. */
	constexpr float AnimSeconds = 0.18f;

	// ── Assets ────────────────────────────────────────────
	inline UFont* Lexend()
	{
		static TWeakObjectPtr<UFont> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UFont>(nullptr, TEXT("/RammsUI/UI/Fonts/Lexend/Lexend-Regular_Font.Lexend-Regular_Font"));
		}
		return Cached.Get();
	}

	inline UMaterialInterface* PanelMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr, TEXT("/RammsUI/UI/Materials/MUI_Panel.MUI_Panel"));
		}
		return Cached.Get();
	}

	/** Lexend at Size in one of its typefaces ("Default", "Light", "Medium", "SemiBold", "Bold"). */
	inline FSlateFontInfo Font(float Size, FName Typeface = TEXT("Default"))
	{
		if (UFont* Lex = Lexend())
		{
			return FSlateFontInfo(Lex, FMath::RoundToInt(Size), Typeface);
		}
		// Not cooked or not mounted: the engine font, so the panel still works.
		return FCoreStyle::GetDefaultFontStyle(Typeface == TEXT("Default") ? TEXT("Regular") : Typeface, FMath::RoundToInt(Size));
	}

	inline FSlateBrush RoundedBrush(const FLinearColor& Colour, float Radius)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Colour);
		Brush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(Radius, Radius, Radius, Radius));
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		return Brush;
	}

	/** The navy gradient panel of RAMMS_Panel; a flat rounded box if the material is missing. */
	inline FSlateBrush CardBrush()
	{
		FSlateBrush Brush = RoundedBrush(CardTint(), CardRadius);
		if (UMaterialInterface* Material = PanelMaterial())
		{
			Brush.SetResourceObject(Material);
		}
		return Brush;
	}

	inline FSlateBrush NoBrush()
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
		return Brush;
	}

	/** A button style that draws only a rounded fill: Normal / Hover / Pressed colours. */
	inline FButtonStyle FlatButton(const FLinearColor& Normal, const FLinearColor& Hovered, const FLinearColor& Pressed, float Radius)
	{
		FButtonStyle Style;
		Style.SetNormal(RoundedBrush(Normal, Radius));
		Style.SetHovered(RoundedBrush(Hovered, Radius));
		Style.SetPressed(RoundedBrush(Pressed, Radius));
		Style.SetDisabled(RoundedBrush(Normal * FLinearColor(1, 1, 1, 0.5f), Radius));
		Style.SetNormalPadding(FMargin(0));
		Style.SetPressedPadding(FMargin(0));
		return Style;
	}
	/** Put Content in Box, centred both ways. */
	inline void SetCentredContent(USizeBox* Box, UWidget* Content)
	{
		if (USizeBoxSlot* BoxSlot = Cast<USizeBoxSlot>(Box->SetContent(Content)))
		{
			BoxSlot->SetHorizontalAlignment(HAlign_Center);
			BoxSlot->SetVerticalAlignment(VAlign_Center);
		}
	}

	/** A Fill size with the given weight. */
	inline FSlateChildSize Weight(float Value)
	{
		FSlateChildSize Size(ESlateSizeRule::Fill);
		Size.Value = FMath::Max(Value, 0.0f);
		return Size;
	}
} // namespace RammsSettingsTheme
