// RammsVirtualViews.h
//
// The project's ready-made views around the wheelchair (virtual cameras), for the view button
// (URammsViewControl): which there are, where each is on a top-down picture of the chair, which is
// in use, and switching to one.
//
// Some object in the world implements IRammsVirtualViews: an actor, or a component on one. The
// component route is for views that are a Blueprint of their own, which a project adapts with a C++
// component rather than by editing it (RammpUI's URammpVirtualViewsComponent, for
// BP_MobileViewsActor's BPI_VirtualCameras). URammsVirtualViewsLibrary finds it.

#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/Interface.h"
#include "RammsVirtualViews.generated.h"

/** One ready-made view. */
USTRUCT(BlueprintType)
struct RAMMSUI_API FRammsVirtualView
{
	GENERATED_BODY()

	/** What SetActiveVirtualView takes, and GetActiveVirtualView answers. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Views")
	FName Id;

	/** What the menu calls it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Views")
	FText Label;

	/** Where its button goes on the diagram (GetVirtualViewDiagram): its centre, 0..1 across and down. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Views")
	FVector2D DiagramPosition = FVector2D(0.5, 0.5);

	/** Its button's icon (drawn white); none: a plain dot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMS|Views")
	TObjectPtr<UTexture2D> Icon;
};

UINTERFACE(Blueprintable, BlueprintType, meta = (DisplayName = "Ramms Virtual Views"))
class RAMMSUI_API URammsVirtualViews : public UInterface
{
	GENERATED_BODY()
};

class RAMMSUI_API IRammsVirtualViews
{
	GENERATED_BODY()

public:
	/** The views there are now, in the order the menu lists them. (Implement all four.) */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Views")
	TArray<FRammsVirtualView> GetVirtualViews() const;

	/** The view in use; None when it is none of GetVirtualViews (another camera has the screen). */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Views")
	FName GetActiveVirtualView() const;

	/** Switch to the view Id (one of GetVirtualViews). */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Views")
	void SetActiveVirtualView(FName Id);

	/** The top-down picture of the chair the views' buttons are placed on, front at the top; none: no picture. */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "RAMMS|Views")
	UTexture2D* GetVirtualViewDiagram() const;
};

UCLASS()
class RAMMSUI_API URammsVirtualViewsLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The world's views: the first actor, or component of one, that implements IRammsVirtualViews. Null when there are none. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Views", meta = (WorldContext = "WorldContextObject"))
	static UObject* FindVirtualViews(const UObject* WorldContextObject);
};
