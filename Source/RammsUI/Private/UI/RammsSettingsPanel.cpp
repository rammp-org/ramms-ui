// RammsSettingsPanel.cpp

#include "UI/RammsSettingsPanel.h"
#include "RammsMapMesh.h"
#include "EngineUtils.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/KismetSystemLibrary.h"
#include "GeneralProjectSettings.h"
#include "IPAddress.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "RammsConnectionStatus.h"
#include "RammsSettingsSubsystem.h"
#include "RammsSettingsTheme.h"
#include "RammsUserSettings.h"
#include "SocketSubsystem.h"
#include "UI/RammsSettingsButton.h"
#include "UI/RammsSettingsControls.h"

#define LOCTEXT_NAMESPACE "RammsSettingsPanel"

using namespace RammsSettingsTheme;

namespace RammsSettingsPanelPrivate
{
	/** The interface sizes the slider steps through. */
	/** A depth in cm as the panel writes it: "5 cm" below a metre, "1.5 m" from there ("0.75 cm"
	 *  under a centimetre). */
	static FText DepthText(float CM)
	{
		FNumberFormattingOptions Options;
		Options.MaximumFractionalDigits = CM < 1.0f ? 2 : 1;
		if (CM >= 100.0f)
		{
			return FText::Format(LOCTEXT("DepthMetres", "{0} m"), FText::AsNumber(CM / 100.0f, &Options));
		}
		return FText::Format(LOCTEXT("DepthCentimetres", "{0} cm"), FText::AsNumber(CM, &Options));
	}

	/** The point fade's start: "Off" for none, else a distance. */
	static FText FadeStartText(float CM)
	{
		return CM < 0.0f ? LOCTEXT("FadeOff", "Off") : DepthText(CM);
	}

	/** How much points grow with distance, as a percentage; "Off" for none. */
	static FText DistanceScaleText(float Scale)
	{
		if (Scale <= 0.0f)
		{
			return LOCTEXT("GrowOff", "Off");
		}
		return FText::Format(LOCTEXT("GrowPercent", "{0}%"), FText::AsNumber(FMath::RoundToInt(Scale * 100.0f)));
	}

	static TArray<float> ScaleSteps()
	{
		TArray<float> Steps;
		for (int32 Percent = 70; Percent <= 160; Percent += 5)
		{
			Steps.Add(Percent / 100.0f);
		}
		return Steps;
	}

	/** This device's IPv4 addresses other than loopback and link-local: what to connect a tool to. */
	static FString LocalAddresses()
	{
		TArray<FString> Found;
		if (ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			TArray<TSharedPtr<FInternetAddr>> Addresses;
			if (Sockets->GetLocalAdapterAddresses(Addresses))
			{
				for (const TSharedPtr<FInternetAddr>& Address : Addresses)
				{
					if (!Address.IsValid() || Address->GetProtocolType() != FNetworkProtocolTypes::IPv4)
					{
						continue;
					}
					const FString Text = Address->ToString(false);
					if (!Text.StartsWith(TEXT("127.")) && !Text.StartsWith(TEXT("169.254.")) && !Text.Equals(TEXT("0.0.0.0")))
					{
						Found.AddUnique(Text);
					}
				}
			}
		}
		return Found.IsEmpty() ? LOCTEXT("NoAddress", "Not connected").ToString() : FString::Join(Found, TEXT("\n"));
	}

	/** How often the Connections rows are read again while the panel is open, in seconds. */
	constexpr float StatusInterval = 0.5f;

	static FLinearColor StatusColour(RammsConnectionStatus::EState State)
	{
		switch (State)
		{
			case RammsConnectionStatus::EState::Active:
				return StatusActive();
			case RammsConnectionStatus::EState::Idle:
				return StatusIdle();
			case RammsConnectionStatus::EState::Error:
				return StatusError();
			default:
				return StatusOff();
		}
	}

	static FString VersionText()
	{
		const UGeneralProjectSettings* Project = GetDefault<UGeneralProjectSettings>();
		return FString::Printf(TEXT("%s  (%s)"), *Project->ProjectVersion, LexToString(FApp::GetBuildConfiguration()));
	}

	static FString EngineText()
	{
		return FString::Printf(TEXT("Unreal Engine %s"), *FEngineVersion::Current().ToString(EVersionComponent::Patch));
	}

	/** A turntable speed as the panel writes it, with how long a turn takes: "0.75°/s  ·  8 min a turn". */
	static FText TurntableText(float DegreesPerSecond)
	{
		FNumberFormattingOptions Options;
		Options.MaximumFractionalDigits = 2;
		const float Seconds = 360.0f / FMath::Max(DegreesPerSecond, 0.01f);
		const FText Turn = Seconds >= 90.0f
			? FText::Format(LOCTEXT("TurnMinutes", "{0} min a turn"), FText::AsNumber(FMath::RoundToInt(Seconds / 60.0f)))
			: FText::Format(LOCTEXT("TurnSeconds", "{0} s a turn"), FText::AsNumber(FMath::RoundToInt(Seconds)));
		return FText::Format(LOCTEXT("TurntableSpeed", "{0}°/s  ·  {1}"), FText::AsNumber(DegreesPerSecond, &Options), Turn);
	}

	/** A share as a percentage: "30%". */
	static FText PercentText(float Amount)
	{
		return FText::Format(LOCTEXT("PercentAmount", "{0}%"), FText::AsNumber(FMath::RoundToInt(Amount * 100.0f)));
	}

	/** The Flat map's colour: "Grey", or the hue's name and angle: "Blue · 210°". */
	static FText FlatHueText(float Hue)
	{
		if (Hue < 0.0f)
		{
			return LOCTEXT("FlatGrey", "Grey");
		}
		const int32 H = FMath::RoundToInt(Hue) % 360;
		const FText Name = H < 15 ? LOCTEXT("HueRed", "Red")
			: H < 45				? LOCTEXT("HueOrange", "Orange")
			: H < 70				? LOCTEXT("HueYellow", "Yellow")
			: H < 150				? LOCTEXT("HueGreen", "Green")
			: H < 195				? LOCTEXT("HueTeal", "Teal")
			: H < 255				? LOCTEXT("HueBlue", "Blue")
			: H < 285				? LOCTEXT("HuePurple", "Purple")
			: H < 340				? LOCTEXT("HuePink", "Pink")
									: LOCTEXT("HueRed2", "Red");
		return FText::Format(LOCTEXT("FlatHue", "{0} · {1}°"), Name, FText::AsNumber(H));
	}

	static FText HoldText(float Seconds)
	{
		if (Seconds < 0.0f)
		{
			return LOCTEXT("HoldAlways", "Always");
		}
		if (Seconds <= 0.0f)
		{
			return LOCTEXT("HoldNone", "Hide at once");
		}
		return FText::Format(LOCTEXT("HoldSeconds", "{0} s"), FText::AsNumber(FMath::RoundToInt(Seconds)));
	}
} // namespace RammsSettingsPanelPrivate

// ── Building ────────────────────────────────────────────

void URammsSettingsPanel::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetIsFocusable(true);

	UOverlay* Root = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	// The dimmed screen: a button, so a tap anywhere off the card closes the panel. It covers the
	// whole HUD, which is what keeps a tap on it from reaching the scene or the HUD underneath.
	Scrim = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Scrim"));
	Scrim->SetStyle(FlatButton(ScrimColor(), ScrimColor(), ScrimColor(), 0.0f));
	// Down and up, like the close button: a precise tap is cancelled by a finger's drift.
	Scrim->SetClickMethod(EButtonClickMethod::DownAndUp);
	Scrim->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	Scrim->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleScrimClicked);
	if (UOverlaySlot* ScrimSlot = Root->AddChildToOverlay(Scrim))
	{
		ScrimSlot->SetHorizontalAlignment(HAlign_Fill);
		ScrimSlot->SetVerticalAlignment(VAlign_Fill);
	}

	CardBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("CardBox"));
	if (UOverlaySlot* CardSlot = Root->AddChildToOverlay(CardBox))
	{
		CardSlot->SetHorizontalAlignment(HAlign_Center);
		CardSlot->SetVerticalAlignment(VAlign_Center);
	}

	UBorder* Card = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Card"));
	Card->SetBrush(CardBrush());
	Card->SetPadding(FMargin(0.0f));
	// Hit-testable, so a tap on the card is the card's and not the scrim's.
	Card->SetVisibility(ESlateVisibility::Visible);
	CardBox->SetContent(Card);

	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Card->SetContent(Column);

	// Header: title, and a round close button the size of a fingertip.
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UVerticalBoxSlot* HeaderSlot = Column->AddChildToVerticalBox(Header))
	{
		HeaderSlot->SetPadding(FMargin(48.0f, 32.0f, 28.0f, 24.0f));
	}
	URammsSettingsIcon* TitleIcon = WidgetTree->ConstructWidget<URammsSettingsIcon>(URammsSettingsIcon::StaticClass());
	TitleIcon->Shape = ERammsSettingsIconShape::Gear;
	TitleIcon->IconSize = 40.0f;
	TitleIcon->Color = TextSecondary();
	if (UHorizontalBoxSlot* IconSlot = Header->AddChildToHorizontalBox(TitleIcon))
	{
		IconSlot->SetVerticalAlignment(VAlign_Center);
		IconSlot->SetPadding(FMargin(0.0f, 0.0f, 20.0f, 0.0f));
	}
	if (UHorizontalBoxSlot* TitleSlot = Header->AddChildToHorizontalBox(MakeText(LOCTEXT("Title", "Settings"), TitleSize, TEXT("SemiBold"), TextPrimary())))
	{
		TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	UButton* CloseButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("CloseButton"));
	CloseButton->SetStyle(FlatButton(FLinearColor(1, 1, 1, 0.08f), FLinearColor(1, 1, 1, 0.16f), FLinearColor(1, 1, 1, 0.24f), 999.0f));
	// Down and up: on a touchscreen a finger drifts a few pixels while it presses, which cancels a
	// precise tap. The header is not in the scroll box, so nothing here needs a precise one.
	CloseButton->SetClickMethod(EButtonClickMethod::DownAndUp);
	CloseButton->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	CloseButton->SetToolTipText(LOCTEXT("CloseTooltip", "Close"));
	CloseButton->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleCloseClicked);
	USizeBox* CloseBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	CloseBox->SetWidthOverride(88.0f);
	CloseBox->SetHeightOverride(88.0f);
	URammsSettingsIcon* CloseIcon = WidgetTree->ConstructWidget<URammsSettingsIcon>(URammsSettingsIcon::StaticClass());
	CloseIcon->Shape = ERammsSettingsIconShape::Close;
	CloseIcon->IconSize = 30.0f;
	CloseIcon->LineWidth = 0.1f;
	SetCentredContent(CloseBox, CloseIcon);
	CloseButton->SetContent(CloseBox);
	if (UHorizontalBoxSlot* CloseSlot = Header->AddChildToHorizontalBox(CloseButton))
	{
		CloseSlot->SetVerticalAlignment(VAlign_Center);
	}

	USizeBox* Rule = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Rule->SetHeightOverride(2.0f);
	UBorder* RuleFill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	RuleFill->SetBrush(RoundedBrush(Divider(), 0.0f));
	Rule->SetContent(RuleFill);
	Column->AddChildToVerticalBox(Rule);

	Scroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("Scroll"));
	Scroll->SetAllowOverscroll(true);
	Scroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
	Scroll->SetScrollbarThickness(FVector2D(6.0f, 6.0f));
	Scroll->SetScrollbarPadding(FMargin(0.0f, 18.0f, 10.0f, 18.0f));
	{
		FScrollBarStyle Bar = FScrollBarStyle::GetDefault();
		Bar.SetVerticalBackgroundImage(NoBrush());
		Bar.SetHorizontalBackgroundImage(NoBrush());
		Bar.SetVerticalTopSlotImage(NoBrush());
		Bar.SetVerticalBottomSlotImage(NoBrush());
		// ImageSize too: the bar is as thick as its brushes ask for, whatever the thickness says.
		auto Thumb = [](float Alpha) {
			FSlateBrush Brush = RoundedBrush(FLinearColor(1, 1, 1, Alpha), 3.0f);
			Brush.ImageSize = FVector2D(6.0f, 6.0f);
			return Brush;
		};
		Bar.SetNormalThumbImage(Thumb(0.22f));
		Bar.SetHoveredThumbImage(Thumb(0.34f));
		Bar.SetDraggedThumbImage(Thumb(0.44f));
		Bar.SetThickness(6.0f);
		Scroll->SetWidgetBarStyle(Bar);

		// No edge shadows: the default style darkens the top and bottom edges whenever there is more
		// to scroll to, as a square band that shows past the card's rounded corners. The thin bar
		// already says there is more.
		FScrollBoxStyle Box = FScrollBoxStyle::GetDefault();
		Box.SetTopShadowBrush(NoBrush());
		Box.SetBottomShadowBrush(NoBrush());
		Box.SetLeftShadowBrush(NoBrush());
		Box.SetRightShadowBrush(NoBrush());
		Scroll->SetWidgetStyle(Box);
	}
	if (UVerticalBoxSlot* ScrollSlot = Column->AddChildToVerticalBox(Scroll))
	{
		// Fill: the card is as tall as its content up to the room the screen has (CardBox's max
		// height), and the sections scroll inside whatever is left under the header.
		ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		// End the scrolling area above the card's rounded bottom corners, so rows never scroll into
		// the curve and get cut off square against it.
		ScrollSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, CardRadius * 0.6f));
	}

	UVerticalBox* Sections = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Sections"));
	if (UScrollBoxSlot* SectionsSlot = Cast<UScrollBoxSlot>(Scroll->AddChild(Sections)))
	{
		// Inset from the card's edges, with room on the right for the scroll bar.
		SectionsSlot->SetPadding(FMargin(30.0f, 0.0f, 30.0f, 30.0f));
	}
	BuildContent(Sections);
	BuildQuitDialog(Root);

	SyncFromSettings();
	ApplyShown();
}

void URammsSettingsPanel::BuildContent(UVerticalBox* Sections)
{
	using namespace RammsSettingsPanelPrivate;

	// ── Camera projection
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ProjectionSection", "Camera projection"));
		UVerticalBox* Control = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		ProjectionControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// In ERammsProjectionMethod's order: an option's index is its method.
		// (Splats, the last, is "3D depth" now: not offered.)
		ProjectionControl->SetOptions({ LOCTEXT("Proj3D", "3D depth"), LOCTEXT("ProjEllipsoid", "Ellipsoid"), LOCTEXT("ProjPlane", "Plane"), LOCTEXT("ProjPoints", "Point cloud") });
		ProjectionControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetProjectionMethod(static_cast<ERammsProjectionMethod>(Index));
			}
			UpdateProjectionHint();
		});
		Control->AddChildToVerticalBox(ProjectionControl);
		ProjectionHint = MakeText(FText::GetEmpty(), RowDescriptionSize, TEXT("Light"), TextMuted(), true);
		if (UVerticalBoxSlot* HintSlot = Control->AddChildToVerticalBox(ProjectionHint))
		{
			HintSlot->SetPadding(FMargin(4.0f, 14.0f, 4.0f, 0.0f));
		}
		AddRow(Section, LOCTEXT("ProjectionTitle", "Projection method"),
			LOCTEXT("ProjectionDesc", "How the camera images are drawn into the 3D scene."), Control, true);

		LegacyDepthControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		LegacyDepthControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetLegacyDepthView(bOn);
			}
			UpdatePGMRows();
			UpdateProjectionHint();
		});
		DepthStyleRows.Append(AddRow(Section, LOCTEXT("LegacyDepthTitle", "Legacy depth view"),
			LOCTEXT("LegacyDepthDesc", "On: the original depth mesh, one surface stretched over the depth image. Off: splats, soft discs on each surface with the camera's gaps filled."),
			LegacyDepthControl, false));

		// The surfaces' shapes: the ellipsoid's top only for "Ellipsoid", the plane's size only for
		// "Plane" (UpdatePGMRows).
		EllipsoidTopControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		EllipsoidTopControl->Setup(URammsUserSettings::GetEllipsoidTopHeightSteps(), [](float CM) {
			return CM <= 0.0f ? LOCTEXT("EllipsoidOpen", "Open (bowl)") : RammsSettingsPanelPrivate::DepthText(CM);
		});
		EllipsoidTopControl->OnCommitted.AddWeakLambda(this, [this](float CM) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetEllipsoidTopHeight(CM);
			}
		});
		EllipsoidRows.Append(AddRow(Section, LOCTEXT("EllipsoidTopTitle", "Ellipsoid top height"),
			LOCTEXT("EllipsoidTopDesc", "How high the ellipsoid reaches above its widest point, where cameras that look upward, such as the fisheyes, are drawn. Open leaves it a bowl. Applies when you let go."),
			EllipsoidTopControl, true));

		PlaneSizeControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		PlaneSizeControl->Setup(URammsUserSettings::GetPlaneSizeSteps(), [](float CM) { return RammsSettingsPanelPrivate::DepthText(CM); });
		PlaneSizeControl->OnCommitted.AddWeakLambda(this, [this](float CM) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPlaneSize(CM);
			}
		});
		PlaneRows.Append(AddRow(Section, LOCTEXT("PlaneSizeTitle", "Plane size"),
			LOCTEXT("PlaneSizeDesc", "How far the plane reaches around the chair, side to side. Smaller leaves out the far floor, where faraway things stretch out; larger shows more. Applies when you let go."),
			PlaneSizeControl, true));

		// The 3D depth mesh's limits: the edge limit only for "3D depth", the depth range for it and
		// "Point cloud" (UpdatePGMRows).
		PGMStretchControl = MakePGMSlider(URammsUserSettings::GetPGMStretchSteps(), [](URammsSettingsSubsystem* Settings, float CM) { Settings->SetPGMMaxEdgeStretch(CM); });
		MeshOnlyRows.Append(AddRow(Section, LOCTEXT("PGMStretchTitle", "3D edge limit"),
			LOCTEXT("PGMStretchDesc", "Drops 3D surfaces stretched across a jump in depth, such as an object's edge against what is behind it. Lower drops more of them and leaves more gaps. Applies when you let go."),
			PGMStretchControl, true));

		PGMDetailControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// Index + 1 is the decimation, as for the point density.
		PGMDetailControl->SetOptions({ LOCTEXT("DetailFull", "Full"), LOCTEXT("DetailHigh", "High"), LOCTEXT("DetailMedium", "Medium"), LOCTEXT("DetailLow", "Low") });
		PGMDetailControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPGMDecimation(Index + 1);
			}
		});
		MeshOnlyRows.Append(AddRow(Section, LOCTEXT("PGMDetailTitle", "3D detail"),
			LOCTEXT("PGMDetailDesc", "How many of the depth camera's pixels the 3D surface is built from. Full shows the most detail and is the most work for the device; High is a quarter of it."),
			PGMDetailControl, true));
		PGMRows.Append(MeshOnlyRows);
		PGMMinDepthControl = MakePGMSlider(URammsUserSettings::GetPGMMinDepthSteps(), [](URammsSettingsSubsystem* Settings, float CM) { Settings->SetPGMMinDepth(CM); });
		PGMRows.Append(AddRow(Section, LOCTEXT("PGMMinTitle", "3D nearest depth"),
			LOCTEXT("PGMMinDesc", "The depth camera's view nearer than this is left out."), PGMMinDepthControl, true));
		PGMMaxDepthControl = MakePGMSlider(URammsUserSettings::GetPGMMaxDepthSteps(), [](URammsSettingsSubsystem* Settings, float CM) { Settings->SetPGMMaxDepth(CM); });
		PGMRows.Append(AddRow(Section, LOCTEXT("PGMMaxTitle", "3D farthest depth"),
			LOCTEXT("PGMMaxDesc", "The depth camera's view farther than this is left out."), PGMMaxDepthControl, true));

		DepthLightingControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		DepthLightingControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDepthViewLighting(bOn);
			}
		});
		PGMRows.Append(AddRow(Section, LOCTEXT("DepthLightingTitle", "3D lighting effects"),
			LOCTEXT("DepthLightingDesc", "Let the 3D view cast shadows and show in reflections. Off is faster."), DepthLightingControl, false));

		// The point cloud's look: only for "Point cloud".
		PointSizeControl = MakePGMSlider(URammsUserSettings::GetPointSizeSteps(), [](URammsSettingsSubsystem* Settings, float CM) { Settings->SetPointSize(CM); });
		PointRows.Append(AddRow(Section, LOCTEXT("PointSizeTitle", "Point size"),
			LOCTEXT("PointSizeDesc", "How wide each point is. Far points are never drawn smaller than a couple of pixels."), PointSizeControl, true));

		PointDensityControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// Index + 1 is the decimation: every pixel, every 2nd, 3rd or 4th in each direction.
		PointDensityControl->SetOptions({ LOCTEXT("DensityFull", "Full"), LOCTEXT("DensityHigh", "High"), LOCTEXT("DensityMedium", "Medium"), LOCTEXT("DensityLow", "Low") });
		PointDensityControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPointDecimation(Index + 1);
			}
		});
		PointRows.Append(AddRow(Section, LOCTEXT("PointDensityTitle", "Point density"),
			LOCTEXT("PointDensityDesc", "How many of the depth camera's pixels get a point. Full shows the most detail and is the most work for the device."), PointDensityControl, true));

		PointColorControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// In ERammsPointColorMode's order.
		PointColorControl->SetOptions({ LOCTEXT("ColourCamera", "Camera"), LOCTEXT("ColourDistance", "Distance"), LOCTEXT("ColourHeight", "Height"), LOCTEXT("ColourSolid", "Solid") });
		PointColorControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPointColorMode(static_cast<ERammsPointColorMode>(Index));
			}
		});
		PointRows.Append(AddRow(Section, LOCTEXT("PointColourTitle", "Point colour"),
			LOCTEXT("PointColourDesc", "Camera: the camera image. Distance: blue near the robot to red far away. Height: blue low to red high. Solid: one colour."), PointColorControl, true));

		RoundPointsControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		RoundPointsControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetRoundPoints(bOn);
			}
		});
		PointRows.Append(AddRow(Section, LOCTEXT("RoundPointsTitle", "Round points"),
			LOCTEXT("RoundPointsDesc", "Off draws square points, which cover a little more and look blockier up close."), RoundPointsControl, false));

		PointGrowControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		PointGrowControl->Setup(URammsUserSettings::GetPointDistanceScaleSteps(), [](float Scale) { return RammsSettingsPanelPrivate::DistanceScaleText(Scale); });
		PointGrowControl->OnCommitted.AddWeakLambda(this, [this](float Scale) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPointSizeDistanceScale(Scale);
			}
		});
		PointRows.Append(AddRow(Section, LOCTEXT("PointGrowTitle", "Grow far points"),
			LOCTEXT("PointGrowDesc", "Draws points farther from the camera larger, and nearer ones smaller; the point size is their size at 1 m. At 100% they grow in step with distance, as the camera's pixels do, so far surfaces fill in like near ones. Applies when you let go."),
			PointGrowControl, true));

		PointFadeStartControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		PointFadeStartControl->Setup(URammsUserSettings::GetPointFadeStartSteps(), [](float CM) { return RammsSettingsPanelPrivate::FadeStartText(CM); });
		PointFadeStartControl->OnCommitted.AddWeakLambda(this, [this](float CM) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetPointFadeStart(CM);
			}
		});
		PointRows.Append(AddRow(Section, LOCTEXT("PointFadeStartTitle", "Fade points beyond"),
			LOCTEXT("PointFadeStartDesc", "Points farther than this from the camera thin out, until none are left. Off shows them all, out to the farthest depth. Applies when you let go."),
			PointFadeStartControl, true));

		PointFadeLengthControl = MakePGMSlider(URammsUserSettings::GetPointFadeLengthSteps(), [](URammsSettingsSubsystem* Settings, float CM) { Settings->SetPointFadeLength(CM); });
		PointRows.Append(AddRow(Section, LOCTEXT("PointFadeLengthTitle", "Fade over"),
			LOCTEXT("PointFadeLengthDesc", "How far past the fade's start the points take to disappear. Shorter is a sharper edge. Applies when you let go."),
			PointFadeLengthControl, true));
	}

	// ── 3D detections
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("DetectionsSection", "3D detections"));

		HoldControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		HoldControl->Setup(URammsUserSettings::GetHoldSteps(), [](float Seconds) { return HoldText(Seconds); });
		HoldControl->OnCommitted.AddWeakLambda(this, [this](float Seconds) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDetectionBoxHoldSeconds(Seconds);
			}
		});
		AddRow(Section, LOCTEXT("HoldTitle", "Keep boxes after last seen"),
			LOCTEXT("HoldDesc", "How long an object's 3D box stays up once the robot stops seeing it. Always keeps it for as long as the robot reports the object."),
			HoldControl, true);

		FadeControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		FadeControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetFadeAgingDetectionBoxes(bOn);
			}
		});
		AddRow(Section, LOCTEXT("FadeTitle", "Fade boxes as they age"),
			LOCTEXT("FadeDesc", "Draw boxes the robot saw a while ago dimmer, with their age on the label."), FadeControl, false);

		LabelsControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		LabelsControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowDetectionLabels(bOn);
			}
		});
		AddRow(Section, LOCTEXT("LabelsTitle", "Box labels"),
			LOCTEXT("LabelsDesc", "Show each object's name above its box."), LabelsControl, false);

		BoxStyleControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// In ERammsEffectStyle's order.
		BoxStyleControl->SetOptions({ LOCTEXT("StyleClassic", "Classic"), LOCTEXT("StyleClean", "Clean"), LOCTEXT("StyleVivid", "Vivid") });
		BoxStyleControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDetectionBoxStyle(static_cast<ERammsEffectStyle>(Index));
			}
		});
		AddRow(Section, LOCTEXT("BoxStyleTitle", "Box style"),
			LOCTEXT("BoxStyleDesc", "Classic: a filled box with a thin outline. Clean: corner brackets and a ring at the base, without animation. Vivid: glowing brackets, and the selected box locks on, with a sweep and a beam."),
			BoxStyleControl, true);
	}

	// ── Guidance zones
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ZonesSection", "Guidance zones"));
		ZoneStyleControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		ZoneStyleControl->SetOptions({ LOCTEXT("ZoneStyleClassic", "Classic"), LOCTEXT("ZoneStyleClean", "Clean"), LOCTEXT("ZoneStyleVivid", "Vivid") });
		ZoneStyleControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetZoneStyle(static_cast<ERammsEffectStyle>(Index));
			}
		});
		AddRow(Section, LOCTEXT("ZoneStyleTitle", "Zone style"),
			LOCTEXT("ZoneStyleDesc", "Classic: a flat outline that pulses. Clean: a soft glow on the floor, dashed where something hides the outline. Vivid: adds a wall of light, beams, and rings and arrows that move until you get there."),
			ZoneStyleControl, true);
	}

	// ── Selection
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("SelectionSection", "Selection"));
		TapOffControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		TapOffControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetTapOffToDeselect(bOn);
			}
		});
		AddRow(Section, LOCTEXT("TapOffTitle", "Tap off to deselect"),
			LOCTEXT("TapOffDesc", "Tapping the 3D view or a camera image, away from any object or button, deselects the selected object."), TapOffControl, false);
	}

	// ── Camera overlay
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("OverlaySection", "Camera overlay"));
		OverlayFitControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// In ERammsCameraOverlayFit's order.
		OverlayFitControl->SetOptions({ LOCTEXT("OverlayFill", "Fill"), LOCTEXT("OverlayFit", "Fit") });
		OverlayFitControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetCameraOverlayFit(static_cast<ERammsCameraOverlayFit>(Index));
			}
		});
		AddRow(Section, LOCTEXT("OverlayFitTitle", "Image"),
			LOCTEXT("OverlayFitDesc", "Fill: the image fills a square frame, its sides cut off. Fit: the whole image, the frame taking its shape."), OverlayFitControl, true);

		RobotOverlayControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		RobotOverlayControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetRobotControlsCameraOverlay(bOn);
			}
		});
		AddRow(Section, LOCTEXT("RobotOverlayTitle", "Robot controls the camera overlay"),
			LOCTEXT("RobotOverlayDesc", "A tap outside the camera overlay doesn't close it: only the robot or the camera button at the top does."), RobotOverlayControl, false);
	}

	// ── 3D view: where the camera turns around
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ViewSection", "3D view"));
		ViewButtonControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		ViewButtonControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowViewButton(bOn);
			}
		});
		AddRow(Section, LOCTEXT("ViewButtonTitle", "View button"),
			LOCTEXT("ViewButtonDesc", "A button at the bottom left of the 3D view that opens a menu of views around the chair: in front, over the shoulder, overhead, the 3D orbit view and more."),
			ViewButtonControl, false);

		OrbitPointControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		OrbitPointControl->Setup(URammsUserSettings::GetOrbitPointAheadSteps(), [](float CM) {
			if (FMath::IsNearlyZero(CM))
			{
				return LOCTEXT("OrbitAtChair", "At the chair");
			}
			return FText::Format(CM > 0.0f ? LOCTEXT("OrbitAhead", "{0} ahead") : LOCTEXT("OrbitBehind", "{0} behind"),
				RammsSettingsPanelPrivate::DepthText(FMath::Abs(CM)));
		});
		OrbitPointControl->OnCommitted.AddWeakLambda(this, [this](float CM) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetOrbitPointAhead(CM);
			}
		});
		AddRow(Section, LOCTEXT("OrbitPointTitle", "Orbit point"),
			LOCTEXT("OrbitPointDesc", "Moves the point the 3D view turns around in front of the wheelchair, where the arm works, or behind it. Applies when you let go."), OrbitPointControl, true);

		DepthSheetImageControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		DepthSheetImageControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDepthSheetCameraImage(bOn);
			}
		});
		AddRow(Section, LOCTEXT("DepthSheetImageTitle", "Camera image on the 3D scene"),
			LOCTEXT("DepthSheetImageDesc", "Paints the camera's picture onto the shapes built from the depth camera. Off shows them plain."),
			DepthSheetImageControl, false);

		// The robot's 3D map: on or off, and (while on) both sides of its surfaces or only the front.
		MapControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		MapControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowMap(bOn);
			}
		});
		AddRow(Section, LOCTEXT("MapTitle", "3D map"),
			LOCTEXT("MapDesc", "Shows the map the robot builds of the places it has seen. Off hides it; it keeps building while hidden."),
			MapControl, false);

		MapTwoSidedControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		MapTwoSidedControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetMapTwoSided(bOn);
			}
		});
		MapRows.Append(AddRow(Section, LOCTEXT("MapTwoSidedTitle", "Map: both sides"),
			LOCTEXT("MapTwoSidedDesc", "Draws the map's surfaces from behind too. Off shows each only from the side the camera saw it, so walls and ceilings don't block the view from outside."),
			MapTwoSidedControl, false));

		MapStyleControl = WidgetTree->ConstructWidget<URammsSettingsSegmented>(URammsSettingsSegmented::StaticClass());
		// In ERammsMapStyle's order.
		MapStyleControl->SetOptions({ LOCTEXT("MapStyleColour", "Colour"), LOCTEXT("MapStyleMuted", "Muted"), LOCTEXT("MapStyleFlat", "Flat"),
			LOCTEXT("MapStyleScan", "Scan") });
		MapStyleControl->OnSelectionChanged.AddWeakLambda(this, [this](int32 Index) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetMapStyle(static_cast<ERammsMapStyle>(Index));
			}
			UpdateMapRows();
		});
		MapRows.Append(AddRow(Section, LOCTEXT("MapStyleTitle", "Map style"),
			LOCTEXT("MapStyleDesc", "Colour: as the camera saw it. Muted: with most of the colour taken out, so boxes and zones stand out. Flat: one even colour, shaded. Scan: like a scan in a game, its triangles drawn as glowing lines."),
			MapStyleControl, true));

		MapColourControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		MapColourControl->Setup(URammsUserSettings::GetMapColourSteps(), [](float Amount) { return RammsSettingsPanelPrivate::PercentText(Amount); });
		MapColourControl->OnCommitted.AddWeakLambda(this, [this](float Amount) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetMapColourAmount(Amount);
			}
		});
		MapColourRows.Append(AddRow(Section, LOCTEXT("MapColourTitle", "Muted colour"),
			LOCTEXT("MapColourDesc", "How much of the camera's colour the Muted map keeps. Applies when you let go."), MapColourControl, true));

		MapFlatColourControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		MapFlatColourControl->Setup(URammsUserSettings::GetMapFlatHueSteps(), [](float Hue) { return RammsSettingsPanelPrivate::FlatHueText(Hue); });
		MapFlatColourControl->OnCommitted.AddWeakLambda(this, [this](float Hue) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetMapFlatHue(Hue);
			}
		});
		// A dot beside the value in the colour the map takes, as it is dragged: the world's map's own
		// colour for that hue on the background in use (a project's map may have colours of its own), or
		// the class's defaults before a map is spawned.
		// "Orange · 30°" is the longest: the track keeps its length as the name changes under the finger.
		MapFlatColourControl->SetValueMinWidth(230.0f);
		MapFlatColourControl->SetSwatch([WeakThis = TWeakObjectPtr<URammsSettingsPanel>(this)](float Hue) {
			const ARammsMapMesh* Map = GetDefault<ARammsMapMesh>();
			if (const UWorld* World = WeakThis.IsValid() ? WeakThis->GetWorld() : nullptr)
			{
				for (TActorIterator<ARammsMapMesh> It(World); It; ++It)
				{
					Map = *It;
					break;
				}
			}
			return Map->GetFlatColour(Hue, URammsUserSettings::Get()->bDarkBackground);
		});
		MapFlatColourRows.Append(AddRow(Section, LOCTEXT("MapFlatColourTitle", "Flat colour"),
			LOCTEXT("MapFlatColourDesc", "The Flat map's colour: grey, or a soft tint of any hue. Applies when you let go."), MapFlatColourControl, true));

		MapFlatOpacityControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		MapFlatOpacityControl->Setup(URammsUserSettings::GetMapFlatOpacitySteps(), [](float Opacity) { return RammsSettingsPanelPrivate::PercentText(Opacity); });
		MapFlatOpacityControl->OnCommitted.AddWeakLambda(this, [this](float Opacity) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetMapFlatOpacity(Opacity);
			}
		});
		MapFlatColourRows.Append(AddRow(Section, LOCTEXT("MapFlatOpacityTitle", "Flat opacity"),
			LOCTEXT("MapFlatOpacityDesc", "How solid the Flat map is. Lower lets you see the boxes, zones and the rest of the map through its walls. Applies when you let go."),
			MapFlatOpacityControl, true));

		// The turntable: the view turning by itself, for demos and recordings. Its speed only while on.
		TurntableControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		TurntableControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetTurntable(bOn);
			}
		});
		AddRow(Section, LOCTEXT("TurntableTitle", "Turntable"),
			LOCTEXT("TurntableDesc", "Turns the 3D view slowly around the chair by itself, for demos and recordings. A drag or pinch still works while it turns."),
			TurntableControl, false);

		TurntableSpeedControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		TurntableSpeedControl->Setup(URammsUserSettings::GetTurntableSpeedSteps(), [](float DegreesPerSecond) {
			return RammsSettingsPanelPrivate::TurntableText(DegreesPerSecond);
		});
		TurntableSpeedControl->OnCommitted.AddWeakLambda(this, [this](float DegreesPerSecond) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetTurntableSpeed(DegreesPerSecond);
			}
		});
		TurntableRows.Append(AddRow(Section, LOCTEXT("TurntableSpeedTitle", "Turntable speed"),
			LOCTEXT("TurntableSpeedDesc", "How fast the view turns. Applies when you let go."), TurntableSpeedControl, true));
	}

	// ── Zoom: for anyone who cannot pinch
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ZoomSection", "Zoom"));
		ZoomButtonControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		ZoomButtonControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowZoomButton(bOn);
			}
		});
		AddRow(Section, LOCTEXT("ZoomButtonTitle", "Zoom button"),
			LOCTEXT("ZoomButtonDesc", "A button at the bottom right of the 3D view that opens a zoom slider."), ZoomButtonControl, false);

		ZoomGestureControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		ZoomGestureControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDoubleTapDragZoom(bOn);
			}
		});
		AddRow(Section, LOCTEXT("ZoomGestureTitle", "Double-tap and drag to zoom"),
			LOCTEXT("ZoomGestureDesc", "Tap the 3D view, then touch it again and slide down to zoom in or up to zoom out, with one finger."), ZoomGestureControl, false);
	}

	// ── Robot arm: buttons that ask the robot to home the arm or open or close the gripper
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ArmSection", "Robot arm"));
		ArmControlsControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		ArmControlsControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowArmControls(bOn);
			}
		});
		AddRow(Section, LOCTEXT("ArmControlsTitle", "Arm controls"),
			LOCTEXT("ArmControlsDesc", "Two buttons at the bottom of the 3D view: the house homes the arm, and the gripper opens or closes the gripper."),
			ArmControlsControl, false);
	}

	// ── Display
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("DisplaySection", "Display"));
		ScaleControl = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
		ScaleControl->Setup(ScaleSteps(), [](float Scale) {
			return FText::Format(LOCTEXT("ScalePercent", "{0}%"), FText::AsNumber(FMath::RoundToInt(Scale * 100.0f)));
		});
		ScaleControl->OnCommitted.AddWeakLambda(this, [this](float Scale) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetInterfaceScale(Scale);
			}
		});
		AddRow(Section, LOCTEXT("ScaleTitle", "Interface size"),
			LOCTEXT("ScaleDesc", "Makes text, buttons and panels larger or smaller. Applies when you let go."), ScaleControl, true);

		DarkBackgroundControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		DarkBackgroundControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetDarkBackground(bOn);
			}
		});
		AddRow(Section, LOCTEXT("DarkBackgroundTitle", "Dark background"),
			LOCTEXT("DarkBackgroundDesc", "A black background behind the 3D view instead of the sky, for more contrast. The chair, the map and the camera images stay lit."),
			DarkBackgroundControl, false);
	}

	// ── Connections: where to reach this device, and what is listening and connected
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("ConnectionsSection", "Connections"));
		AddressText = AddInfoRow(Section, LOCTEXT("AddressTitle", "IP address"), FText::FromString(LocalAddresses()));
		for (const RammsConnectionStatus::FRow& Row : RammsConnectionStatus::Describe(this))
		{
			AddStatusRow(Section, Row.Title);
		}
		RefreshConnections();
	}

	// ── Debugging
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("DebuggingSection", "Debugging"));
		CameraPosesControl = WidgetTree->ConstructWidget<URammsSettingsSwitch>(URammsSettingsSwitch::StaticClass());
		CameraPosesControl->OnChanged.AddWeakLambda(this, [this](bool bOn) {
			if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
			{
				Settings->SetShowCameraPoses(bOn);
			}
		});
		AddRow(Section, LOCTEXT("CameraPosesTitle", "Camera positions"),
			LOCTEXT("CameraPosesDesc", "Marks where each camera's position from the robot puts it on the chair: its direction, its view, and its name and place in metres (x forward, y left, z up). For checking the cameras' transforms."),
			CameraPosesControl, false);
	}

	// ── About
	{
		UVerticalBox* Section = AddSection(Sections, LOCTEXT("AboutSection", "About"));
		AddInfoRow(Section, LOCTEXT("VersionTitle", "Version"), FText::FromString(VersionText()));
		AddInfoRow(Section, LOCTEXT("EngineTitle", "Engine"), FText::FromString(EngineText()));
	}

	// ── Reset and Quit: side by side where the card is wide enough, stacked full width where it is
	// not (portrait at a large interface size). Precise taps, since they are in the scrolling list.
	ActionsRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("Actions"));
	if (UVerticalBoxSlot* RowSlot = Sections->AddChildToVerticalBox(ActionsRow))
	{
		RowSlot->SetHorizontalAlignment(HAlign_Center);
		RowSlot->SetPadding(FMargin(0.0f, 40.0f, 0.0f, 12.0f));
	}
	ActionsColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ActionsStacked"));
	ActionsColumn->SetVisibility(ESlateVisibility::Collapsed);
	if (UVerticalBoxSlot* ColumnSlot = Sections->AddChildToVerticalBox(ActionsColumn))
	{
		ColumnSlot->SetHorizontalAlignment(HAlign_Fill);
		ColumnSlot->SetPadding(FMargin(0.0f, 40.0f, 0.0f, 12.0f));
	}
	ResetButton = MakeTextButton(TEXT("ResetButton"), LOCTEXT("Reset", "Reset all settings"), FLinearColor(1, 1, 1, 0.08f), FLinearColor(1, 1, 1, 0.14f), FLinearColor(1, 1, 1, 0.2f), 360.0f);
	ResetButton->SetClickMethod(EButtonClickMethod::PreciseClick);
	ResetButton->SetTouchMethod(EButtonTouchMethod::PreciseTap);
	ResetButton->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleResetClicked);
	QuitButton = MakeTextButton(TEXT("QuitButton"), FText::Format(LOCTEXT("Quit", "Quit {0}"), FText::FromString(FApp::GetProjectName())), Danger(), DangerHover(),
		DangerPressed(), 300.0f);
	QuitButton->SetClickMethod(EButtonClickMethod::PreciseClick);
	QuitButton->SetTouchMethod(EButtonTouchMethod::PreciseTap);
	QuitButton->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleQuitClicked);
	bActionsStacked = true; // so the first layout puts them in the row
	LayoutActions(TNumericLimits<float>::Max());
}

void URammsSettingsPanel::LayoutActions(float ContentWidth)
{
	if (!ResetButton || !QuitButton || !ActionsRow || !ActionsColumn)
	{
		return;
	}
	// What the row needs: each button's minimum width (or its text, if a translation is wider) and
	// the 24 units between them.
	constexpr float Between = 24.0f;
	const float		Needed = FMath::Max(360.0f, static_cast<float>(ResetButton->GetDesiredSize().X))
		+ FMath::Max(300.0f, static_cast<float>(QuitButton->GetDesiredSize().X)) + Between;
	const bool bStack = ContentWidth < Needed;
	if (bStack == bActionsStacked && ResetButton->GetParent())
	{
		return;
	}
	bActionsStacked = bStack;
	ResetButton->RemoveFromParent();
	QuitButton->RemoveFromParent();
	if (bStack)
	{
		// Full width, one over the other, Quit last.
		for (UButton* Button : { ResetButton.Get(), QuitButton.Get() })
		{
			if (UVerticalBoxSlot* ButtonSlot = ActionsColumn->AddChildToVerticalBox(Button))
			{
				ButtonSlot->SetHorizontalAlignment(HAlign_Fill);
				ButtonSlot->SetPadding(FMargin(0.0f, Button == QuitButton ? Between * 0.5f : 0.0f, 0.0f, Button == ResetButton ? Between * 0.5f : 0.0f));
			}
		}
	}
	else
	{
		for (UButton* Button : { ResetButton.Get(), QuitButton.Get() })
		{
			if (UHorizontalBoxSlot* ButtonSlot = ActionsRow->AddChildToHorizontalBox(Button))
			{
				ButtonSlot->SetPadding(FMargin(Button == QuitButton ? Between * 0.5f : 0.0f, 0.0f, Button == ResetButton ? Between * 0.5f : 0.0f, 0.0f));
			}
		}
	}
	ActionsRow->SetVisibility(bStack ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	ActionsColumn->SetVisibility(bStack ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

URammsSettingsSlider* URammsSettingsPanel::MakePGMSlider(const TArray<float>& Steps, TFunction<void(URammsSettingsSubsystem*, float)> Set)
{
	URammsSettingsSlider* Slider = WidgetTree->ConstructWidget<URammsSettingsSlider>(URammsSettingsSlider::StaticClass());
	Slider->Setup(Steps, [](float CM) { return RammsSettingsPanelPrivate::DepthText(CM); });
	Slider->OnCommitted.AddWeakLambda(this, [this, Set](float CM) {
		if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
		{
			Set(Settings, CM);
		}
	});
	return Slider;
}

UButton* URammsSettingsPanel::MakeTextButton(FName Name, const FText& Label, const FLinearColor& Fill, const FLinearColor& Hover, const FLinearColor& Pressed, float MinWidth)
{
	using namespace RammsSettingsTheme;
	UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
	Button->SetStyle(FlatButton(Fill, Hover, Pressed, ControlRadius + 6.0f));
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Box->SetHeightOverride(SegmentHeight);
	Box->SetMinDesiredWidth(MinWidth);
	UTextBlock* Text = MakeText(Label, ControlTextSize, TEXT("Medium"), TextPrimary());
	SetCentredContent(Box, Text);
	if (USizeBoxSlot* TextSlot = Cast<USizeBoxSlot>(Text->Slot))
	{
		TextSlot->SetPadding(FMargin(28.0f, 0.0f));
	}
	Button->SetContent(Box);
	return Button;
}

void URammsSettingsPanel::BuildQuitDialog(UOverlay* Root)
{
	using namespace RammsSettingsTheme;

	// Over the card: a darker backdrop that cancels when tapped, and a small card with the question.
	UOverlay* Layer = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("QuitLayer"));
	Layer->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* LayerSlot = Root->AddChildToOverlay(Layer))
	{
		LayerSlot->SetHorizontalAlignment(HAlign_Fill);
		LayerSlot->SetVerticalAlignment(VAlign_Fill);
	}
	QuitLayer = Layer;

	UButton* Backdrop = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("QuitBackdrop"));
	Backdrop->SetStyle(FlatButton(SRGB(0, 0, 0, 0.45f), SRGB(0, 0, 0, 0.45f), SRGB(0, 0, 0, 0.45f), 0.0f));
	Backdrop->SetClickMethod(EButtonClickMethod::DownAndUp);
	Backdrop->SetTouchMethod(EButtonTouchMethod::DownAndUp);
	Backdrop->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleQuitCancelled);
	if (UOverlaySlot* BackdropSlot = Layer->AddChildToOverlay(Backdrop))
	{
		BackdropSlot->SetHorizontalAlignment(HAlign_Fill);
		BackdropSlot->SetVerticalAlignment(VAlign_Fill);
	}

	USizeBox* DialogBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("QuitDialog"));
	DialogBox->SetWidthOverride(680.0f);
	if (UOverlaySlot* DialogSlot = Layer->AddChildToOverlay(DialogBox))
	{
		DialogSlot->SetHorizontalAlignment(HAlign_Center);
		DialogSlot->SetVerticalAlignment(VAlign_Center);
		DialogSlot->SetPadding(FMargin(CardMargin));
	}
	UBorder* Dialog = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Dialog->SetBrush(CardBrush());
	Dialog->SetPadding(FMargin(48.0f, 40.0f, 48.0f, 40.0f));
	Dialog->SetVisibility(ESlateVisibility::Visible); // a tap on the dialog is not a tap on the backdrop
	DialogBox->SetContent(Dialog);

	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Dialog->SetContent(Column);
	const FText Project = FText::FromString(FApp::GetProjectName());
	Column->AddChildToVerticalBox(MakeText(FText::Format(LOCTEXT("QuitTitle", "Quit {0}?"), Project), RowTitleSize + 6.0f, TEXT("SemiBold"), TextPrimary(), true));
	if (UVerticalBoxSlot* BodySlot = Column->AddChildToVerticalBox(MakeText(
			FText::Format(LOCTEXT("QuitBody", "{0} closes on this device until it's started again."), Project), RowDescriptionSize + 2.0f,
			TEXT("Light"), TextSecondary(), true)))
	{
		BodySlot->SetPadding(FMargin(0.0f, 14.0f, 0.0f, 36.0f));
	}

	// Cancel and Quit, down and up (nothing here scrolls), Quit on the right in the danger red.
	UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	Column->AddChildToVerticalBox(Buttons);
	UButton* Cancel = MakeTextButton(TEXT("QuitCancel"), LOCTEXT("QuitCancel", "Cancel"), FLinearColor(1, 1, 1, 0.08f), FLinearColor(1, 1, 1, 0.14f), FLinearColor(1, 1, 1, 0.2f), 0.0f);
	Cancel->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleQuitCancelled);
	UButton* Confirm = MakeTextButton(TEXT("QuitConfirm"), LOCTEXT("QuitConfirm", "Quit"), Danger(), DangerHover(), DangerPressed(), 0.0f);
	Confirm->OnClicked.AddDynamic(this, &URammsSettingsPanel::HandleQuitConfirmed);
	for (UButton* Button : { Cancel, Confirm })
	{
		Button->SetClickMethod(EButtonClickMethod::DownAndUp);
		Button->SetTouchMethod(EButtonTouchMethod::DownAndUp);
		if (UHorizontalBoxSlot* ButtonSlot = Buttons->AddChildToHorizontalBox(Button))
		{
			ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			ButtonSlot->SetPadding(FMargin(Button == Cancel ? 0.0f : 10.0f, 0.0f, Button == Cancel ? 10.0f : 0.0f, 0.0f));
		}
	}
}

UVerticalBox* URammsSettingsPanel::AddSection(UVerticalBox* Sections, const FText& Title)
{
	UTextBlock*	   Heading = MakeText(Title.ToUpper(), SectionTitleSize, TEXT("SemiBold"), TextMuted());
	FSlateFontInfo HeadingFont = Heading->GetFont();
	HeadingFont.LetterSpacing = 120;
	Heading->SetFont(HeadingFont);
	if (UVerticalBoxSlot* HeadingSlot = Sections->AddChildToVerticalBox(Heading))
	{
		HeadingSlot->SetPadding(FMargin(16.0f, Sections->GetChildrenCount() > 1 ? 36.0f : 24.0f, 16.0f, 14.0f));
	}

	UBorder* Group = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	Group->SetBrush(RoundedBrush(SectionFill(), SectionRadius));
	Group->SetPadding(FMargin(0.0f));
	Sections->AddChildToVerticalBox(Group);

	UVerticalBox* Rows = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Group->SetContent(Rows);
	RowsInSection = 0;
	return Rows;
}

UWidget* URammsSettingsPanel::AddDivider(UVerticalBox* Section)
{
	// A line between rows of a section, none above its first.
	if (RowsInSection++ == 0)
	{
		return nullptr;
	}
	USizeBox* Line = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	Line->SetHeightOverride(2.0f);
	UBorder* LineFill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	LineFill->SetBrush(RoundedBrush(Divider(), 0.0f));
	Line->SetContent(LineFill);
	if (UVerticalBoxSlot* LineSlot = Section->AddChildToVerticalBox(Line))
	{
		LineSlot->SetPadding(FMargin(32.0f, 0.0f));
	}
	return Line;
}

TArray<UWidget*> URammsSettingsPanel::AddRow(UVerticalBox* Section, const FText& Title, const FText& Description, UWidget* Control, bool bControlBelow)
{
	TArray<UWidget*> Added;
	if (UWidget* Line = AddDivider(Section))
	{
		Added.Add(Line);
	}

	UVerticalBox* Words = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Words->AddChildToVerticalBox(MakeText(Title, RowTitleSize, TEXT("Medium"), TextPrimary(), true));
	if (!Description.IsEmpty())
	{
		if (UVerticalBoxSlot* DescSlot = Words->AddChildToVerticalBox(MakeText(Description, RowDescriptionSize, TEXT("Light"), TextSecondary(), true)))
		{
			DescSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		}
	}

	const FMargin RowPadding(32.0f, 26.0f, 32.0f, 28.0f);
	if (bControlBelow)
	{
		// Wide controls (choices, sliders) get the row's full width under the words: in portrait
		// there is no room beside them, and a full-width slider is the easier one to hit.
		UVerticalBox* Row = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
		Row->AddChildToVerticalBox(Words);
		if (UVerticalBoxSlot* ControlSlot = Row->AddChildToVerticalBox(Control))
		{
			ControlSlot->SetPadding(FMargin(0.0f, 22.0f, 0.0f, 0.0f));
		}
		if (UVerticalBoxSlot* RowSlot = Section->AddChildToVerticalBox(Row))
		{
			RowSlot->SetPadding(RowPadding);
		}
		Added.Add(Row);
		return Added;
	}

	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UHorizontalBoxSlot* WordsSlot = Row->AddChildToHorizontalBox(Words))
	{
		WordsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		WordsSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UHorizontalBoxSlot* ControlSlot = Row->AddChildToHorizontalBox(Control))
	{
		ControlSlot->SetVerticalAlignment(VAlign_Center);
		ControlSlot->SetPadding(FMargin(28.0f, 0.0f, 0.0f, 0.0f));
	}
	if (UVerticalBoxSlot* RowSlot = Section->AddChildToVerticalBox(Row))
	{
		RowSlot->SetPadding(RowPadding);
	}
	Added.Add(Row);
	return Added;
}

UTextBlock* URammsSettingsPanel::AddInfoRow(UVerticalBox* Section, const FText& Title, const FText& Value)
{
	AddDivider(Section);
	// The name keeps its width and the value takes the rest, wrapping there: a value is the long
	// part (a version string, several addresses), a name never is.
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UHorizontalBoxSlot* TitleSlot = Row->AddChildToHorizontalBox(MakeText(Title, RowTitleSize, TEXT("Medium"), TextPrimary())))
	{
		TitleSlot->SetVerticalAlignment(VAlign_Top);
	}
	UTextBlock* ValueText = MakeText(Value, RowDescriptionSize + 2.0f, TEXT("Default"), TextSecondary(), true);
	ValueText->SetJustification(ETextJustify::Right);
	if (UHorizontalBoxSlot* ValueSlot = Row->AddChildToHorizontalBox(ValueText))
	{
		ValueSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ValueSlot->SetVerticalAlignment(VAlign_Center);
		ValueSlot->SetPadding(FMargin(28.0f, 2.0f, 0.0f, 0.0f));
	}
	if (UVerticalBoxSlot* RowSlot = Section->AddChildToVerticalBox(Row))
	{
		RowSlot->SetPadding(FMargin(32.0f, 24.0f, 32.0f, 24.0f));
	}
	return ValueText;
}

void URammsSettingsPanel::AddStatusRow(UVerticalBox* Section, const FText& Title)
{
	AddDivider(Section);

	// A dot, the server's name and its state on one line; the port and what is connected or
	// arriving under them, lined up with the name. The words say everything the dot does.
	constexpr float Dot = 18.0f;
	constexpr float DotGap = 18.0f;
	UHorizontalBox* Head = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());

	USizeBox* DotBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	DotBox->SetWidthOverride(Dot);
	DotBox->SetHeightOverride(Dot);
	UBorder* DotFill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
	DotFill->SetBrush(RoundedBrush(FLinearColor::White, Dot * 0.5f));
	DotFill->SetBrushColor(StatusOff());
	DotBox->SetContent(DotFill);
	if (UHorizontalBoxSlot* DotSlot = Head->AddChildToHorizontalBox(DotBox))
	{
		DotSlot->SetVerticalAlignment(VAlign_Center);
		DotSlot->SetPadding(FMargin(0.0f, 0.0f, DotGap, 0.0f));
	}
	if (UHorizontalBoxSlot* TitleSlot = Head->AddChildToHorizontalBox(MakeText(Title, RowTitleSize, TEXT("Medium"), TextPrimary(), true)))
	{
		TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		TitleSlot->SetVerticalAlignment(VAlign_Center);
	}
	UTextBlock* State = MakeText(FText::GetEmpty(), RowDescriptionSize + 2.0f, TEXT("Medium"), TextPrimary());
	if (UHorizontalBoxSlot* StateSlot = Head->AddChildToHorizontalBox(State))
	{
		StateSlot->SetVerticalAlignment(VAlign_Center);
		StateSlot->SetPadding(FMargin(24.0f, 0.0f, 0.0f, 0.0f));
	}

	UTextBlock*	  Detail = MakeText(FText::GetEmpty(), RowDescriptionSize, TEXT("Light"), TextSecondary(), true);
	UVerticalBox* Row = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Row->AddChildToVerticalBox(Head);
	if (UVerticalBoxSlot* DetailSlot = Row->AddChildToVerticalBox(Detail))
	{
		DetailSlot->SetPadding(FMargin(Dot + DotGap, 6.0f, 0.0f, 0.0f));
	}
	if (UVerticalBoxSlot* RowSlot = Section->AddChildToVerticalBox(Row))
	{
		RowSlot->SetPadding(FMargin(32.0f, 24.0f, 32.0f, 26.0f));
	}

	StatusDots.Add(DotFill);
	StatusStates.Add(State);
	StatusDetails.Add(Detail);
}

UTextBlock* URammsSettingsPanel::MakeText(const FText& Text, float Size, FName Typeface, const FLinearColor& Colour, bool bWrap)
{
	UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Block->SetText(Text);
	Block->SetFont(Font(Size, Typeface));
	Block->SetColorAndOpacity(FSlateColor(Colour));
	Block->SetAutoWrapText(bWrap);
	return Block;
}

// ── Values ──────────────────────────────────────────────

void URammsSettingsPanel::SyncFromSettings(bool bInstant)
{
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	if (ProjectionControl)
	{
		// The method in use, which until the operator picks one is the level's own.
		const URammsSettingsSubsystem* Subsystem = URammsSettingsSubsystem::Get(this);
		const ERammsProjectionMethod   Method = Subsystem ? Subsystem->GetProjectionInUse() : Settings->ProjectionMethod;
		ProjectionControl->SetSelectedIndex(static_cast<int32>(Method == ERammsProjectionMethod::Splats ? ERammsProjectionMethod::Depth3D : Method));
	}
	if (LegacyDepthControl)
	{
		LegacyDepthControl->SetIsOn(Settings->bLegacyDepthView, bInstant);
	}
	UpdateProjectionHint();
	if (HoldControl)
	{
		HoldControl->SetValue(Settings->DetectionBoxHoldSeconds);
	}
	if (FadeControl)
	{
		FadeControl->SetIsOn(Settings->bFadeAgingDetectionBoxes, bInstant);
	}
	if (LabelsControl)
	{
		LabelsControl->SetIsOn(Settings->bShowDetectionLabels, bInstant);
	}
	if (ScaleControl)
	{
		ScaleControl->SetValue(Settings->InterfaceScale);
	}
	if (DarkBackgroundControl)
	{
		DarkBackgroundControl->SetIsOn(Settings->bDarkBackground, bInstant);
	}
	if (const URammsSettingsSubsystem* Subsystem = URammsSettingsSubsystem::Get(this))
	{
		// The limits in use: the scene's own until the operator moves a slider.
		float Stretch = 0.0f, MinDepth = 0.0f, MaxDepth = 0.0f;
		Subsystem->GetPGMInUse(Stretch, MinDepth, MaxDepth);
		if (PGMStretchControl)
		{
			PGMStretchControl->SetValue(Stretch);
		}
		if (PGMMinDepthControl)
		{
			PGMMinDepthControl->SetValue(MinDepth);
		}
		if (PGMMaxDepthControl)
		{
			PGMMaxDepthControl->SetValue(MaxDepth);
		}
		if (PGMDetailControl)
		{
			const int32 Decimation = Subsystem->GetPGMDecimationInUse();
			PGMDetailControl->SetSelectedIndex(Decimation >= 1 && Decimation <= 4 ? Decimation - 1 : INDEX_NONE);
		}
	}
	if (DepthLightingControl)
	{
		DepthLightingControl->SetIsOn(Settings->bDepthViewLighting, bInstant);
	}
	if (PointSizeControl)
	{
		PointSizeControl->SetValue(Settings->PointSizeCM);
	}
	if (PointDensityControl)
	{
		PointDensityControl->SetSelectedIndex(FMath::Clamp(Settings->PointDecimation, 1, 4) - 1);
	}
	if (PointColorControl)
	{
		PointColorControl->SetSelectedIndex(static_cast<int32>(Settings->PointColorMode));
	}
	if (RoundPointsControl)
	{
		RoundPointsControl->SetIsOn(Settings->bRoundPoints, bInstant);
	}
	if (PointGrowControl)
	{
		PointGrowControl->SetValue(Settings->PointSizeDistanceScale);
	}
	if (PointFadeStartControl)
	{
		PointFadeStartControl->SetValue(Settings->PointFadeStartCM);
	}
	if (PointFadeLengthControl)
	{
		PointFadeLengthControl->SetValue(Settings->PointFadeLengthCM);
	}
	if (OrbitPointControl)
	{
		OrbitPointControl->SetValue(Settings->OrbitPointAheadCM);
	}
	if (DepthSheetImageControl)
	{
		DepthSheetImageControl->SetIsOn(Settings->bDepthSheetCameraImage, bInstant);
	}
	if (MapControl)
	{
		MapControl->SetIsOn(Settings->bShowMap, bInstant);
	}
	if (MapTwoSidedControl)
	{
		MapTwoSidedControl->SetIsOn(Settings->bMapTwoSided, bInstant);
	}
	if (MapStyleControl)
	{
		MapStyleControl->SetSelectedIndex(static_cast<int32>(Settings->MapStyle));
	}
	if (MapColourControl)
	{
		MapColourControl->SetValue(Settings->MapColourAmount);
	}
	if (MapFlatColourControl)
	{
		MapFlatColourControl->SetValue(Settings->MapFlatHue);
	}
	if (MapFlatOpacityControl)
	{
		MapFlatOpacityControl->SetValue(Settings->MapFlatOpacity);
	}
	UpdateMapRows();
	if (TurntableControl)
	{
		TurntableControl->SetIsOn(Settings->bTurntable, bInstant);
	}
	if (TurntableSpeedControl)
	{
		TurntableSpeedControl->SetValue(Settings->TurntableDegreesPerSecond);
	}
	UpdateTurntableRows();
	if (EllipsoidTopControl)
	{
		EllipsoidTopControl->SetValue(Settings->EllipsoidTopHeightCM);
	}
	if (PlaneSizeControl)
	{
		PlaneSizeControl->SetValue(Settings->PlaneSizeCM);
	}
	if (ZoomButtonControl)
	{
		ZoomButtonControl->SetIsOn(Settings->bShowZoomButton, bInstant);
	}
	if (CameraPosesControl)
	{
		CameraPosesControl->SetIsOn(Settings->bShowCameraPoses, bInstant);
	}
	if (ViewButtonControl)
	{
		ViewButtonControl->SetIsOn(Settings->bShowViewButton, bInstant);
	}
	if (ArmControlsControl)
	{
		ArmControlsControl->SetIsOn(Settings->bShowArmControls, bInstant);
	}
	if (ZoomGestureControl)
	{
		ZoomGestureControl->SetIsOn(Settings->bDoubleTapDragZoom, bInstant);
	}
	if (TapOffControl)
	{
		TapOffControl->SetIsOn(Settings->bTapOffToDeselect, bInstant);
	}
	if (OverlayFitControl)
	{
		OverlayFitControl->SetSelectedIndex(static_cast<int32>(Settings->CameraOverlayFit));
	}
	if (BoxStyleControl)
	{
		BoxStyleControl->SetSelectedIndex(static_cast<int32>(Settings->DetectionBoxStyle));
	}
	if (ZoneStyleControl)
	{
		ZoneStyleControl->SetSelectedIndex(static_cast<int32>(Settings->ZoneStyle));
	}
	if (RobotOverlayControl)
	{
		RobotOverlayControl->SetIsOn(Settings->bRobotControlsCameraOverlay, bInstant);
	}
}

void URammsSettingsPanel::UpdatePGMRows()
{
	const ERammsProjectionMethod Method = ProjectionControl ? static_cast<ERammsProjectionMethod>(ProjectionControl->GetSelectedIndex()) : ERammsProjectionMethod::Plane;
	const bool					 b3D = Method == ERammsProjectionMethod::Depth3D || Method == ERammsProjectionMethod::Splats;
	const bool					 bLegacy = URammsUserSettings::Get()->bLegacyDepthView;
	const bool					 bMesh = b3D && bLegacy;
	const bool					 bPoints = Method == ERammsProjectionMethod::PointCloud || (b3D && !bLegacy);
	auto Show = [](const TArray<TObjectPtr<UWidget>>& Rows, bool bShow) {
		for (UWidget* Row : Rows)
		{
			if (Row)
			{
				Row->SetVisibility(bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
			}
		}
	};
	// The depth range for both; then the edge limit for the mesh only.
	Show(PGMRows, bMesh || bPoints);
	Show(MeshOnlyRows, bMesh);
	Show(PointRows, bPoints);
	Show(EllipsoidRows, Method == ERammsProjectionMethod::Ellipsoid);
	Show(PlaneRows, Method == ERammsProjectionMethod::Plane);
	Show(DepthStyleRows, b3D);
}

void URammsSettingsPanel::UpdateTurntableRows()
{
	const bool bOn = URammsUserSettings::Get()->bTurntable;
	for (UWidget* Row : TurntableRows)
	{
		if (Row)
		{
			Row->SetVisibility(bOn ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
}

void URammsSettingsPanel::UpdateMapRows()
{
	const URammsUserSettings* Settings = URammsUserSettings::Get();
	const bool				  bOn = Settings->bShowMap;
	for (UWidget* Row : MapRows)
	{
		if (Row)
		{
			Row->SetVisibility(bOn ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
	const bool bColour = bOn && Settings->MapStyle == ERammsMapStyle::Muted;
	for (UWidget* Row : MapColourRows)
	{
		if (Row)
		{
			Row->SetVisibility(bColour ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
	const bool bFlat = bOn && Settings->MapStyle == ERammsMapStyle::Flat;
	for (UWidget* Row : MapFlatColourRows)
	{
		if (Row)
		{
			Row->SetVisibility(bFlat ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
}

bool URammsSettingsPanel::IsMapFlatColourRowShown() const
{
	return MapFlatColourRows.Num() > 0 && MapFlatColourRows.Last() && MapFlatColourRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::IsMapColourRowShown() const
{
	return MapColourRows.Num() > 0 && MapColourRows.Last() && MapColourRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::AreMapRowsShown() const
{
	return MapRows.Num() > 0 && MapRows.Last() && MapRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::AreTurntableRowsShown() const
{
	return TurntableRows.Num() > 0 && TurntableRows.Last() && TurntableRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::ArePointRowsShown() const
{
	return PointRows.Num() > 0 && PointRows.Last() && PointRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::AreEllipsoidRowsShown() const
{
	return EllipsoidRows.Num() > 0 && EllipsoidRows.Last() && EllipsoidRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::ArePlaneRowsShown() const
{
	return PlaneRows.Num() > 0 && PlaneRows.Last() && PlaneRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

bool URammsSettingsPanel::ArePGMRowsShown() const
{
	return PGMRows.Num() > 0 && PGMRows.Last() && PGMRows.Last()->GetVisibility() != ESlateVisibility::Collapsed;
}

void URammsSettingsPanel::UpdateProjectionHint()
{
	UpdatePGMRows();
	if (!ProjectionHint || !ProjectionControl)
	{
		return;
	}
	switch (static_cast<ERammsProjectionMethod>(ProjectionControl->GetSelectedIndex()))
	{
		case ERammsProjectionMethod::Depth3D:
			ProjectionHint->SetText(URammsUserSettings::Get()->bLegacyDepthView
				? LOCTEXT("Hint3D", "The depth camera's 3D reconstruction: images land on the shapes the robot measured.")
				: LOCTEXT("Hint3DSplats", "What the depth camera measured, as soft splats laid on each surface: the camera's gaps filled, and the last frames kept a moment, like Gaussian splatting live."));
			break;
		case ERammsProjectionMethod::Ellipsoid:
			ProjectionHint->SetText(LOCTEXT("HintEllipsoid", "Flat images projected onto a dome around the robot."));
			break;
		case ERammsProjectionMethod::Plane:
			ProjectionHint->SetText(LOCTEXT("HintPlane", "Flat images projected onto a plane."));
			break;
		case ERammsProjectionMethod::PointCloud:
			ProjectionHint->SetText(LOCTEXT("HintPoints", "What the depth camera measured, as points: nothing is stretched across gaps, and the colour can show the camera image, distance or height."));
			break;
		case ERammsProjectionMethod::Splats:
			ProjectionHint->SetText(LOCTEXT("HintSplats", "What the depth camera measured, as soft overlapping splats laid on each surface: a smooth, live look, like Gaussian splatting."));
			break;
		default:
			ProjectionHint->SetText(FText::GetEmpty());
			break;
	}
}

void URammsSettingsPanel::RefreshConnections()
{
	const TArray<RammsConnectionStatus::FRow> Rows = RammsConnectionStatus::Describe(this);
	for (int32 Index = 0; Index < Rows.Num() && Index < StatusStates.Num(); ++Index)
	{
		StatusDots[Index]->SetBrushColor(RammsSettingsPanelPrivate::StatusColour(Rows[Index].State));
		StatusStates[Index]->SetText(Rows[Index].StateText);
		StatusDetails[Index]->SetText(Rows[Index].Detail);
	}
}

void URammsSettingsPanel::HandleSettingChanged(FName SettingName)
{
	// A reset (None) or a change made somewhere other than this panel: show what is now set. Not
	// instant, so a switch the user just flipped keeps sliding, and one a reset moved slides too.
	SyncFromSettings(false);
}

// ── Open / close ────────────────────────────────────────

void URammsSettingsPanel::NativeConstruct()
{
	Super::NativeConstruct();
	if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->OnSettingsChanged.AddUniqueDynamic(this, &URammsSettingsPanel::HandleSettingChanged);
	}
	UpdateLayout();
}

void URammsSettingsPanel::NativeDestruct()
{
	if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->OnSettingsChanged.RemoveDynamic(this, &URammsSettingsPanel::HandleSettingChanged);
	}
	Super::NativeDestruct();
}

void URammsSettingsPanel::Open()
{
	bClosing = false;
	HideQuitConfirm();
	SyncFromSettings();
	// The address may have changed since the panel was built (a network joined).
	if (AddressText)
	{
		AddressText->SetText(FText::FromString(RammsSettingsPanelPrivate::LocalAddresses()));
	}
	RefreshConnections();
	StatusRefreshIn = RammsSettingsPanelPrivate::StatusInterval;
	if (Scroll)
	{
		Scroll->ScrollToStart();
	}
	SetKeyboardFocus();
}

void URammsSettingsPanel::Reopen()
{
	if (bClosing)
	{
		bClosing = false;
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	SetKeyboardFocus();
}

void URammsSettingsPanel::Close()
{
	bClosing = true;
	// Not hit-testable while it fades: a second tap during the fade goes to whatever is under it.
	SetVisibility(ESlateVisibility::HitTestInvisible);
}

void URammsSettingsPanel::HandleScrimClicked()
{
	Close();
}

void URammsSettingsPanel::HandleCloseClicked()
{
	Close();
}

void URammsSettingsPanel::ShowQuitConfirm()
{
	if (QuitLayer)
	{
		QuitLayer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	SetKeyboardFocus(); // Escape or back cancels it
}

void URammsSettingsPanel::HideQuitConfirm()
{
	if (QuitLayer)
	{
		QuitLayer->SetVisibility(ESlateVisibility::Collapsed);
	}
}

bool URammsSettingsPanel::IsQuitConfirmOpen() const
{
	return QuitLayer && QuitLayer->GetVisibility() != ESlateVisibility::Collapsed;
}

void URammsSettingsPanel::HandleQuitClicked()
{
	ShowQuitConfirm();
}

void URammsSettingsPanel::HandleQuitCancelled()
{
	HideQuitConfirm();
}

void URammsSettingsPanel::HandleQuitConfirmed()
{
	HideQuitConfirm();
	UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, false);
}

void URammsSettingsPanel::HandleResetClicked()
{
	if (URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this))
	{
		Settings->ResetToDefaults();
	}
}

void URammsSettingsPanel::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	UpdateLayout();
	if (!bClosing && (StatusRefreshIn -= InDeltaTime) <= 0.0f)
	{
		StatusRefreshIn = RammsSettingsPanelPrivate::StatusInterval;
		RefreshConnections();
	}

	const float Target = bClosing ? 0.0f : 1.0f;
	if (Shown != Target)
	{
		const float Step = FMath::Min(InDeltaTime, 0.1f) / AnimSeconds;
		Shown = Target > Shown ? FMath::Min(Target, Shown + Step) : FMath::Max(Target, Shown - Step);
		ApplyShown();
	}
	if (bClosing && Shown <= 0.0f)
	{
		URammsSettingsSubsystem* Settings = URammsSettingsSubsystem::Get(this);
		RemoveFromParent();
		// Hand keyboard and gamepad focus back to the game, which had it before the panel took it.
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
		if (Settings)
		{
			Settings->NotifyPanelClosed(this);
		}
	}
	else if (!bClosing && GetVisibility() != ESlateVisibility::SelfHitTestInvisible)
	{
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
}

void URammsSettingsPanel::ApplyShown()
{
	// Ease out: fast at first, settling into place.
	const float Eased = 1.0f - (1.0f - Shown) * (1.0f - Shown);
	if (Scrim)
	{
		Scrim->SetRenderOpacity(Eased);
	}
	if (CardBox)
	{
		CardBox->SetRenderOpacity(Eased);
		CardBox->SetRenderTranslation(FVector2D(0.0f, (1.0f - Eased) * 40.0f));
	}
}

void URammsSettingsPanel::UpdateLayout()
{
	if (!CardBox)
	{
		return;
	}
	// In Slate units, so the card keeps the same margins whatever the DPI and interface scale.
	const float		Scale = FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), 0.01f);
	const FVector2D View = UWidgetLayoutLibrary::GetViewportSize(this) / Scale;
	if (View.X <= 1.0 || View.Equals(LaidOutFor, 0.5))
	{
		return;
	}
	LaidOutFor = View;
	// Most of the screen either way up: the full width less a margin in portrait, a centred column
	// in landscape (lines of text much wider than this are hard to read), and the full height less a
	// margin. The card is only as tall as its content when that is shorter.
	const bool	bPortrait = View.Y >= View.X;
	const float Width = bPortrait ? View.X - 2.0f * CardMargin : FMath::Min(View.X - 2.0f * CardMargin, FMath::Max(CardMaxWidth, View.X * 0.62f));
	const float Height = View.Y - 2.0f * CardMargin;
	CardBox->SetWidthOverride(FMath::Max(Width, 320.0f));
	CardBox->SetMaxDesiredHeight(FMath::Max(Height, 320.0f));
	CardSize = FVector2D(FMath::Max(Width, 320.0f), FMath::Max(Height, 320.0f));
	// The sections are inset 30 units each side, and the scroll bar runs in the right inset.
	LayoutActions(CardSize.X - 60.0f);
}

// ── Input ───────────────────────────────────────────────

FReply URammsSettingsPanel::NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right || Key == EKeys::Android_Back)
	{
		// Back out of the quit dialog first, then the panel.
		if (IsQuitConfirmOpen())
		{
			HideQuitConfirm();
		}
		else
		{
			Close();
		}
		return FReply::Handled();
	}
	return Super::NativeOnKeyDown(InGeometry, InKeyEvent);
}

FReply URammsSettingsPanel::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnTouchStarted(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnTouchEnded(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnTouchMoved(const FGeometry& InGeometry, const FPointerEvent& InGestureEvent)
{
	// A drag on the dimmed area or the card must not orbit the camera behind the panel.
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

FReply URammsSettingsPanel::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
