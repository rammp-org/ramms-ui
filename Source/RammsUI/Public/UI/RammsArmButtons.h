// RammsArmButtons.h
//
// The arm buttons: two round buttons at the bottom middle of the 3D scene, between the view button
// (URammsViewControl, bottom left) and the zoom button (URammsZoomControl, bottom right), the same
// size and look. One has a house on it, to home the arm; the other a gripper holding a ball, to open
// or close the gripper.
//
// The UI does not move the arm. A tap sends an event to the robot through the bridge's outbound
// UIEventsJson property (URammsBridgeSubsystem::PostArmControl), the property the remote is already
// subscribed to for taps:
//
//   {"event_type": "arm_control", "action": "home_arm", "seq": 42}
//   {"event_type": "arm_control", "action": "toggle_gripper", "seq": 43}
//
// The robot does the rest. The UI keeps no gripper state: each tap of the gripper button asks for
// the other state, whatever that is.
//
// While the engine panel (RAMMS_Panel) is where the buttons would be, they rise above it, as the
// zoom and view buttons do. They step aside (hide) while the view button's card is open, which
// covers the bottom of the screen.
//
// URammsSettingsSubsystem puts it on the viewport while the operator's "Arm controls" setting is on
// (off by default). Built in code, like the zoom and view buttons.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "RammsArmButtons.generated.h"

class UButton;
class UHorizontalBox;
class UWidget;

UCLASS(NotBlueprintable)
class RAMMSUI_API URammsArmButtons : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The action of the home button's event ("home_arm"). */
	static const FString HomeArmAction;

	/** The action of the gripper button's event ("toggle_gripper"). */
	static const FString ToggleGripperAction;

	/** For tests: tap the button whose event carries Action ("home_arm" or "toggle_gripper"); false for any other. */
	UFUNCTION(BlueprintCallable, Category = "RAMMS|Arm")
	bool SimulateTap(const FString& Action);

	/** Whether the buttons show now (they step aside while the view button's card is open). */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Arm")
	bool AreButtonsShown() const { return bButtonsShown; }

	/** For tests: the buttons' distance from the bottom of the screen now (Slate units); more while they are above the engine panel. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Arm")
	float GetBottomOffset() const { return BottomOffset; }

	/** For tests: how many taps each button has sent since it was made. */
	UFUNCTION(BlueprintPure, Category = "RAMMS|Arm")
	int32 GetHomeTaps() const { return HomeTaps; }

	UFUNCTION(BlueprintPure, Category = "RAMMS|Arm")
	int32 GetGripperTaps() const { return GripperTaps; }

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	UFUNCTION()
	void HandleHomeClicked();

	UFUNCTION()
	void HandleGripperClicked();

	/** Send the event, and light the button up for a moment so the tap is seen to have gone. */
	void Send(const FString& Action, UButton* Which);
	void UpdateLook();

	UButton* MakeRoundButton(FName Name, UWidget* Content);
	UWidget* MakeHouse();
	UWidget* MakeGripper();

	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> Row;

	UPROPERTY(Transient)
	TObjectPtr<UButton> HomeButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> GripperButton;

	/** The engine panels (RAMMS_Panel) to keep clear of, and the top bar's settings gear. */
	TArray<TWeakObjectPtr<class URammsInteractionPanelBase>> Panels;
	TWeakObjectPtr<UWidget>									TopBar;
	float													FindAgainIn = 0.0f;

	float BottomOffset = 0.0f;
	bool  bButtonsShown = true;

	/** Seconds left of each button's lit look after a tap. */
	float HomeLit = 0.0f;
	float GripperLit = 0.0f;
	bool  bHomeLitShown = false;
	bool  bGripperLitShown = false;

	int32 HomeTaps = 0;
	int32 GripperTaps = 0;
};
