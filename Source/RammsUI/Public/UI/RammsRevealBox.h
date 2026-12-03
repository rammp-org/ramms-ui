// RammsRevealBox.h
//
// A box for a widget that slides in from the bottom by its render translation, as W_RAMMS_UI's engine
// panel (RAMMS_Panel) does with its ShowPanel animation. A render translation moves a widget without
// changing its layout, so a panel slid off the screen still kept its full height in the vertical box
// and the camera overlay above it never got that room. In this box it takes only the part that is on
// screen: none while it is out, all of it once it is in, and the overlay above grows and shrinks with
// the slide, in step with the animation.

#pragma once

#include "Components/ContentWidget.h"
#include "CoreMinimal.h"
#include "RammsRevealBox.generated.h"

class SRammsRevealBox;

UCLASS(meta = (DisplayName = "Ramms Reveal Box"))
class RAMMSUI_API URammsRevealBox : public UContentWidget
{
	GENERATED_BODY()

public:
	/** The height the box takes now (its child's height less the part slid off). */
	UFUNCTION(BlueprintPure, Category = "Reveal Box")
	float GetRevealedHeight() const;

	virtual void ReleaseSlateResources(bool bReleaseChildren) override;

#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void				OnSlotAdded(UPanelSlot* InSlot) override;
	virtual void				OnSlotRemoved(UPanelSlot* InSlot) override;

private:
	TSharedPtr<SRammsRevealBox> MyRevealBox;
};
