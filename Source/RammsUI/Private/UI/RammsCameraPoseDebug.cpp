// RammsCameraPoseDebug.cpp

#include "UI/RammsCameraPoseDebug.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/LineBatchComponent.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "RammsCameraProjectionManager.h"
#include "RammsCameraProjectorComponent.h"
#include "RammsSettingsTheme.h"
#include "Rendering/DrawElements.h"
#include "Engine/EngineTypes.h"
#include "UObject/UObjectIterator.h"

namespace SettingsTheme = RammsSettingsTheme;

namespace RammsCameraPoseDebugPrivate
{
	constexpr float LabelFontSize = 18.0f;
	const FVector2D LabelPadding(12.0f, 6.0f);

	/** A colour for a camera, the same every time for the same name, light enough to read white text on darkened. */
	FLinearColor ColourFor(const FString& Name)
	{
		const uint32 Hash = GetTypeHash(Name);
		return FLinearColor::MakeFromHSV8(static_cast<uint8>(Hash & 0xFF), 170, 255);
	}

	/** The half-angle of a view across Size pixels with a focal length of Focal pixels, for the lens model. */
	float HalfAngle(float Size, float Focal, ERammsCameraModel Model)
	{
		const float Half = Size * 0.5f / FMath::Max(Focal, 1.0f);
		// An equidistant (fisheye) lens maps angle to radius linearly; a pinhole by its tangent.
		const float Angle = Model == ERammsCameraModel::Equidistant ? Half : FMath::Atan(Half);
		return FMath::Min(Angle, FMath::DegreesToRadians(75.0f));
	}
} // namespace RammsCameraPoseDebugPrivate

namespace PoseDebug = RammsCameraPoseDebugPrivate;

void URammsCameraPoseDebug::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UWorld* World = GetWorld(); World && !IsDesignTime())
	{
		Lines = NewObject<ULineBatchComponent>(World->GetWorldSettings() ? static_cast<UObject*>(World->GetWorldSettings()) : static_cast<UObject*>(World), TEXT("RammsCameraPoseLines"));
		Lines->bCalculateAccurateBounds = false;
		Lines->RegisterComponentWithWorld(World);
	}
}

void URammsCameraPoseDebug::NativeDestruct()
{
	if (Lines)
	{
		Lines->Flush();
		Lines->DestroyComponent();
		Lines = nullptr;
	}
	Marked.Reset();
	Super::NativeDestruct();
}

void URammsCameraPoseDebug::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!Lines)
	{
		return;
	}
	// Drawn again every frame: the chair moves, and a transform may arrive at any time.
	Lines->Flush();
	Marked.Reset();
	const UWorld* World = GetWorld();
	for (TObjectIterator<URammsCameraProjectionManager> It; It; ++It)
	{
		const URammsCameraProjectionManager* Manager = *It;
		if (Manager->IsTemplate() || Manager->GetWorld() != World)
		{
			continue;
		}
		const AActor* Chair = Manager->GetOwner();
		if (Chair)
		{
			// The chair's own origin and axes (base_link, for the robot's transforms): what the
			// positions are measured from. Forward red, left green, up blue.
			const FTransform Base = Chair->GetActorTransform();
			const FVector	 B = Base.GetLocation();
			const float		 Long = AxisLengthCM * 1.6f;
			Lines->DrawLine(B, B + Base.GetUnitAxis(EAxis::X) * Long, FLinearColor::Red, SDPG_Foreground, LineThicknessCM * 1.5f);
			Lines->DrawLine(B, B - Base.GetUnitAxis(EAxis::Y) * Long, FLinearColor::Green, SDPG_Foreground, LineThicknessCM * 1.5f);
			Lines->DrawLine(B, B + Base.GetUnitAxis(EAxis::Z) * Long, FLinearColor(0.1f, 0.3f, 1.0f), SDPG_Foreground, LineThicknessCM * 1.5f);
		}
		for (const FString& StreamID : Manager->GetProjectorStreamIDs())
		{
			const URammsCameraProjectorComponent* Projector = Manager->GetProjector(StreamID);
			if (!Projector)
			{
				continue;
			}
			FMarked& Mark = Marked.AddDefaulted_GetRef();
			Mark.StreamID = StreamID;
			Mark.Location = Projector->GetComponentLocation();
			// The label at the far end of its view: cameras on one chair looking different ways spread out.
			Mark.LabelAnchor = Mark.Location + Projector->GetForwardVector() * ViewDepthCM;
			Mark.Colour = PoseDebug::ColourFor(StreamID);
			// From the chair's origin, in metres, as the robot writes it: Unreal's y is to the right.
			const FVector Local = Chair ? Chair->GetActorTransform().InverseTransformPosition(Mark.Location) : Mark.Location;
			Mark.ChairMetres = FVector(Local.X, -Local.Y, Local.Z) / 100.0;
			DrawCamera(*Projector, Mark.Colour);
		}
	}
}

void URammsCameraPoseDebug::DrawCamera(const URammsCameraProjectorComponent& Projector, const FLinearColor& Colour)
{
	const FTransform T = Projector.GetComponentTransform();
	const FVector	 O = T.GetLocation();
	const FVector	 Forward = T.GetUnitAxis(EAxis::X);
	const FVector	 Right = T.GetUnitAxis(EAxis::Y);
	const FVector	 Up = T.GetUnitAxis(EAxis::Z);
	const uint8		 Over = SDPG_Foreground; // over the chair, which would otherwise hide most of them

	// Axes: forward (the optical axis) red, right green, up blue.
	Lines->DrawLine(O, O + Forward * AxisLengthCM, FLinearColor::Red, Over, LineThicknessCM);
	Lines->DrawLine(O, O + Right * AxisLengthCM * 0.6f, FLinearColor::Green, Over, LineThicknessCM);
	Lines->DrawLine(O, O + Up * AxisLengthCM * 0.6f, FLinearColor(0.1f, 0.3f, 1.0f), Over, LineThicknessCM);

	// The view's edges out to ViewDepthCM, from the intrinsics: a lens's own field of view.
	const float TanX = FMath::Tan(PoseDebug::HalfAngle(static_cast<float>(Projector.ImageWidth), Projector.FocalLengthX, Projector.CameraModel));
	const float TanY = FMath::Tan(PoseDebug::HalfAngle(static_cast<float>(Projector.ImageHeight), Projector.FocalLengthY, Projector.CameraModel));
	const FVector Centre = O + Forward * ViewDepthCM;
	const FVector DX = Right * (ViewDepthCM * TanX);
	const FVector DY = Up * (ViewDepthCM * TanY);
	const FVector Corners[4] = { Centre - DX + DY, Centre + DX + DY, Centre + DX - DY, Centre - DX - DY };
	const float	  Thin = LineThicknessCM * 0.6f;
	for (int32 I = 0; I < 4; ++I)
	{
		Lines->DrawLine(O, Corners[I], Colour, Over, Thin);
		Lines->DrawLine(Corners[I], Corners[(I + 1) % 4], Colour, Over, Thin);
	}
	// Which way is up in the image: a tick on the top edge.
	Lines->DrawLine((Corners[0] + Corners[1]) * 0.5f, (Corners[0] + Corners[1]) * 0.5f + Up * (ViewDepthCM * 0.15f), Colour, Over, Thin);
}

int32 URammsCameraPoseDebug::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Result = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	UWorld*		World = GetWorld();
	APlayerController* Controller = GetOwningPlayer();
	if (!Controller && World)
	{
		Controller = UGameplayStatics::GetPlayerController(World, 0);
	}
	if (!Controller || !FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
	{
		return Result;
	}
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateFontInfo				NameFont = SettingsTheme::Font(PoseDebug::LabelFontSize, TEXT("Medium"));
	const FSlateFontInfo				NumberFont = SettingsTheme::Font(PoseDebug::LabelFontSize - 3.0f, TEXT("Light"));
	const FSlateBrush					Plate = SettingsTheme::RoundedBrush(FLinearColor::White, 12.0f);

	// Each label centred on the far end of its camera's view, then moved down, label by label from the
	// top, off any already placed that it would cover.
	struct FPlaced
	{
		const FMarked* Mark = nullptr;
		FVector2D	   At, PlatePos, PlateSize, NameSize, NumberSize;
		FString		   Name, Numbers;
	};
	TArray<FPlaced> Placed;
	for (const FMarked& Mark : Marked)
	{
		FPlaced	  L;
		FVector2D Anchor;
		L.Mark = &Mark;
		if (!UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Controller, Mark.Location, L.At, false)
			|| !UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(Controller, Mark.LabelAnchor, Anchor, false))
		{
			continue;
		}
		// "camera/fisheye_front_left/color" names the camera "fisheye_front_left".
		L.Name = Mark.StreamID;
		L.Name.RemoveFromStart(TEXT("camera/"));
		L.Name.RemoveFromEnd(TEXT("/color"));
		L.Numbers = FString::Printf(TEXT("%.2f, %.2f, %.2f m"), Mark.ChairMetres.X, Mark.ChairMetres.Y, Mark.ChairMetres.Z);
		L.NameSize = Measure->Measure(L.Name, NameFont);
		L.NumberSize = Measure->Measure(L.Numbers, NumberFont);
		L.PlateSize = FVector2D(FMath::Max(L.NameSize.X, L.NumberSize.X) + PoseDebug::LabelPadding.X * 2.0f,
			L.NameSize.Y + L.NumberSize.Y + PoseDebug::LabelPadding.Y * 2.0f);
		L.PlatePos = Anchor - L.PlateSize * 0.5f;
		Placed.Add(MoveTemp(L));
	}
	Placed.Sort([](const FPlaced& A, const FPlaced& B) { return A.PlatePos.Y < B.PlatePos.Y; });
	for (int32 I = 1; I < Placed.Num(); ++I)
	{
		for (int32 Pass = 0; Pass < 8; ++Pass)
		{
			bool bMoved = false;
			for (int32 J = 0; J < I; ++J)
			{
				const FPlaced& Other = Placed[J];
				FPlaced&	   L = Placed[I];
				if (L.PlatePos.X < Other.PlatePos.X + Other.PlateSize.X && Other.PlatePos.X < L.PlatePos.X + L.PlateSize.X
					&& L.PlatePos.Y < Other.PlatePos.Y + Other.PlateSize.Y && Other.PlatePos.Y < L.PlatePos.Y + L.PlateSize.Y)
				{
					L.PlatePos.Y = Other.PlatePos.Y + Other.PlateSize.Y + 4.0f;
					bMoved = true;
				}
			}
			if (!bMoved)
			{
				break;
			}
		}
	}

	int32			Layer = LayerId + 1;
	const FVector2D Dot(10.0f, 10.0f);
	// A dot on each camera, under every label.
	for (const FPlaced& L : Placed)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(Dot, FSlateLayoutTransform(L.At - Dot * 0.5f)), &Plate,
			ESlateDrawEffect::None, L.Mark->Colour);
	}
	++Layer;
	for (const FPlaced& L : Placed)
	{
		const FMarked&	 Mark = *L.Mark;
		const FString&	 Name = L.Name;
		const FString&	 Numbers = L.Numbers;
		const FVector2D& NameSize = L.NameSize;
		const FVector2D& NumberSize = L.NumberSize;
		const FVector2D& PlateSize = L.PlateSize;
		const FVector2D& PlatePos = L.PlatePos;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(PlateSize, FSlateLayoutTransform(PlatePos)), &Plate,
			ESlateDrawEffect::None, FLinearColor(0.02f, 0.03f, 0.08f, 0.8f));
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(NameSize, FSlateLayoutTransform(PlatePos + PoseDebug::LabelPadding)),
			Name, NameFont, ESlateDrawEffect::None, Mark.Colour);
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 1,
			AllottedGeometry.ToPaintGeometry(NumberSize, FSlateLayoutTransform(PlatePos + PoseDebug::LabelPadding + FVector2D(0.0f, NameSize.Y))), Numbers, NumberFont,
			ESlateDrawEffect::None, FLinearColor(0.9f, 0.92f, 0.96f));
		Layer += 2;
	}
	return FMath::Max(Result, Layer);
}

TArray<FString> URammsCameraPoseDebug::GetMarkedCameras() const
{
	TArray<FString> Names;
	for (const FMarked& Mark : Marked)
	{
		Names.Add(Mark.StreamID);
	}
	return Names;
}

bool URammsCameraPoseDebug::GetMarkedPosition(const FString& StreamID, FVector& OutMetres) const
{
	for (const FMarked& Mark : Marked)
	{
		if (Mark.StreamID == StreamID)
		{
			OutMetres = Mark.ChairMetres;
			return true;
		}
	}
	return false;
}
