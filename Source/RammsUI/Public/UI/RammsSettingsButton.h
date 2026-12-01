// RammsSettingsButton.h
//
// The gear in the top bar (RAMMS_StatusBar) that opens the settings panel, and the line icons the
// panel draws for itself.
//
// The icons are drawn as anti-aliased lines rather than textures: they stay sharp at whatever size
// the DPI scale and the operator's interface size make them, take their colour from a property, and
// need no asset cooked.

#pragma once

#include "Components/Widget.h"
#include "CoreMinimal.h"
#include "RammsSettingsButton.generated.h"

class SButton;

/** Which line icon URammsSettingsIcon draws. */
UENUM(BlueprintType)
enum class ERammsSettingsIconShape : uint8
{
	Gear,
	Close,
};

/** A line icon, drawn to fit its box. */
UCLASS(meta = (DisplayName = "RAMMS Settings Icon"))
class RAMMSUI_API URammsSettingsIcon : public UWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Icon")
	ERammsSettingsIconShape Shape = ERammsSettingsIconShape::Gear;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Icon")
	FLinearColor Color = FLinearColor::White;

	/** Line width as a fraction of the icon's size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Icon", meta = (ClampMin = "0.02", ClampMax = "0.3"))
	float LineWidth = 0.095f;

	/** Size it asks for, in Slate units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Icon")
	float IconSize = 40.0f;

	UFUNCTION(BlueprintCallable, Category = "Icon")
	void SetColor(FLinearColor InColor);

	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	TSharedPtr<class SRammsSettingsIcon> MyIcon;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnRammsSettingsButtonClicked);

/**
 * The settings gear for a top bar: a round, touch-sized button with a gear in it that opens (or
 * closes) the settings panel through URammsSettingsSubsystem. Drop it into any widget blueprint;
 * it needs no setup.
 */
UCLASS(meta = (DisplayName = "RAMMS Settings Button"))
class RAMMSUI_API URammsSettingsButton : public UWidget
{
	GENERATED_BODY()

public:
	/** The gear's size, Slate units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings Button")
	float IconSize = 44.0f;

	/** Space around the gear that still takes the tap, so a small icon is not a small target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings Button")
	FMargin HitPadding = FMargin(14.0f, 8.0f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings Button")
	FLinearColor IconColor = FLinearColor::White;

	/** Open the settings panel when clicked. Off: only OnClicked fires. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings Button")
	bool bOpensSettings = true;

	UPROPERTY(BlueprintAssignable, Category = "Settings Button")
	FOnRammsSettingsButtonClicked OnClicked;

	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	FReply HandleClicked();

	TSharedPtr<SButton> MyButton;
	FButtonStyle		ButtonStyle;
};
