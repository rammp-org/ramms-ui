#include "RammsGuidanceZones.h"

#include "Components/LineBatchComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "RammsBridgeSubsystem.h"
#include "RammsDetectionWorldMarkers.h"
#include "RammsMapMesh.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogRammsZones, Log, All);

TArray<TWeakObjectPtr<ARammsGuidanceZones>> ARammsGuidanceZones::Live;

/** The effects of every zone this tick, as one mesh section: vertices in the world, colours with alpha. */
struct FRammsZoneMesh
{
	TArray<FVector>		 Vertices;
	TArray<int32>		 Triangles;
	TArray<FLinearColor> Colours;

	void Quad(const FVector& A, const FVector& B, const FVector& C, const FVector& D,
		const FLinearColor& CA, const FLinearColor& CB, const FLinearColor& CC, const FLinearColor& CD)
	{
		const int32 I = Vertices.Num();
		Vertices.Append({ A, B, C, D });
		Colours.Append({ CA, CB, CC, CD });
		Triangles.Append({ I, I + 1, I + 2, I, I + 2, I + 3 });
	}

	/** A flat strip on the floor from A to B, Width wide. */
	void Strip(const FVector& A, const FVector& B, float Width, const FLinearColor& Colour)
	{
		const FVector Across = FVector::CrossProduct((B - A).GetSafeNormal(), FVector::UpVector) * (Width * 0.5f);
		Quad(A - Across, B - Across, B + Across, A + Across, Colour, Colour, Colour, Colour);
	}
};

namespace RammsGuidanceZones
{
	constexpr double MetresToUU = 100.0;

	/** {"X":..,"Y":..,"Z":..} or [x, y, z] in ROS axes (metres) to Unreal (cm, Y negated). */
	static bool ReadVector(const FJsonObject& Object, const TCHAR* Field, FVector& Out, bool bAxes)
	{
		const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
		if (!Value.IsValid())
		{
			return false;
		}
		double						   V[3] = { 0.0, 0.0, 0.0 };
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		const TSharedPtr<FJsonObject>*		  Fields = nullptr;
		if (Value->TryGetArray(Array) && Array->Num() >= 2)
		{
			for (int32 I = 0; I < FMath::Min(3, Array->Num()); ++I)
			{
				if (!(*Array)[I].IsValid() || !(*Array)[I]->TryGetNumber(V[I]))
				{
					return false;
				}
			}
		}
		else if (Value->TryGetObject(Fields) && Fields && Fields->IsValid())
		{
			static const TCHAR* const Keys[] = { TEXT("X"), TEXT("Y"), TEXT("Z") };
			for (int32 I = 0; I < 3; ++I)
			{
				if (!(*Fields)->TryGetNumberField(Keys[I], V[I]) && !(*Fields)->TryGetNumberField(FString(Keys[I]).ToLower(), V[I]) && I < 2)
				{
					return false;
				}
			}
		}
		else
		{
			return false;
		}
		// A size has no sign to flip; a position's Y does.
		Out = FVector(V[0], bAxes ? -V[1] : V[1], V[2]) * MetresToUU;
		if (!bAxes)
		{
			Out = Out.GetAbs();
		}
		return true;
	}

	/** A rotation in ROS axes to Unreal's: conjugated by the Y flip, as RammsDetectionWorldMarkers does. */
	static FRotator RosRotationToUnreal(const FQuat& Ros)
	{
		const FMatrix Basis(FPlane(1, 0, 0, 0), FPlane(0, -1, 0, 0), FPlane(0, 0, 1, 0), FPlane(0, 0, 0, 1));
		return (Basis.GetTransposed() * FQuatRotationMatrix(Ros) * Basis).ToQuat().GetNormalized().Rotator();
	}

	static ERammsZoneShape ShapeOf(const FString& Text)
	{
		if (Text.Equals(TEXT("chair"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("chair_pose"), ESearchCase::IgnoreCase)
			|| Text.Equals(TEXT("pose"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneShape::ChairPose;
		}
		if (Text.Equals(TEXT("box"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneShape::Box;
		}
		return ERammsZoneShape::Area;
	}

	static ERammsZoneFrame FrameOf(const FString& Text)
	{
		if (Text.Equals(TEXT("map"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("odom"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneFrame::Map;
		}
		if (Text.Equals(TEXT("object"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneFrame::Object;
		}
		return ERammsZoneFrame::Robot;
	}

	static ERammsZoneState StateOf(const FString& Text)
	{
		if (Text.Equals(TEXT("ok"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("valid"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneState::Ok;
		}
		if (Text.Equals(TEXT("warning"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneState::Warning;
		}
		if (Text.Equals(TEXT("avoid"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("error"), ESearchCase::IgnoreCase)
			|| Text.Equals(TEXT("invalid"), ESearchCase::IgnoreCase))
		{
			return ERammsZoneState::Avoid;
		}
		return ERammsZoneState::Target;
	}

	static FColor WithAlpha(const FColor& Colour, float Alpha)
	{
		FColor Out = Colour;
		Out.A = static_cast<uint8>(FMath::Clamp(Alpha, 0.0f, 1.0f) * 255.0f);
		return Out;
	}
} // namespace RammsGuidanceZones

// -- Parsing ------------------------------------------------------------------------------------------

bool ARammsGuidanceZones::ParseZones(const FString& Json, TArray<FRammsGuidanceZone>& OutZones)
{
	using namespace RammsGuidanceZones;
	OutZones.Reset();
	TSharedPtr<FJsonObject>		   Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (Json.IsEmpty() || !FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Root->TryGetArrayField(TEXT("zones"), List) || !List)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *List)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object || !Object->IsValid())
		{
			continue;
		}
		const FJsonObject&	Fields = **Object;
		FRammsGuidanceZone& Zone = OutZones.AddDefaulted_GetRef();

		FString Text;
		Fields.TryGetStringField(TEXT("zone_id"), Zone.ZoneId);
		Fields.TryGetStringField(TEXT("label"), Zone.Label);
		if (Fields.TryGetStringField(TEXT("shape"), Text))
		{
			Zone.Shape = ShapeOf(Text);
		}
		if (Fields.TryGetStringField(TEXT("frame"), Text))
		{
			Zone.Frame = FrameOf(Text);
		}
		if (Fields.TryGetStringField(TEXT("instance_id"), Text) && !Text.IsEmpty())
		{
			Zone.InstanceId = FName(*Text);
			// An instance_id says what the zone is relative to, even without "frame".
			if (!Fields.HasField(TEXT("frame")))
			{
				Zone.Frame = ERammsZoneFrame::Object;
			}
		}
		if (Fields.TryGetStringField(TEXT("state"), Text))
		{
			Zone.State = StateOf(Text);
		}
		ReadVector(Fields, TEXT("position_m"), Zone.Position, true);
		ReadVector(Fields, TEXT("size_m"), Zone.Size, false);

		const TSharedPtr<FJsonObject>* Quat = nullptr;
		double						   Yaw = 0.0;
		double						   X = 0.0, Y = 0.0, Z = 0.0, W = 1.0;
		if (Fields.TryGetObjectField(TEXT("orientation"), Quat) && Quat && Quat->IsValid()
			&& (*Quat)->TryGetNumberField(TEXT("X"), X) && (*Quat)->TryGetNumberField(TEXT("Y"), Y)
			&& (*Quat)->TryGetNumberField(TEXT("Z"), Z) && (*Quat)->TryGetNumberField(TEXT("W"), W)
			&& FQuat(X, Y, Z, W).SizeSquared() > UE_KINDA_SMALL_NUMBER)
		{
			Zone.Rotation = RosRotationToUnreal(FQuat(X, Y, Z, W).GetNormalized());
		}
		else if (Fields.TryGetNumberField(TEXT("yaw_deg"), Yaw))
		{
			Zone.Rotation = RosRotationToUnreal(FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(Yaw)));
		}

		double Tolerance = 0.0;
		if (Fields.TryGetNumberField(TEXT("tolerance_m"), Tolerance) && Tolerance > 0.0)
		{
			Zone.ToleranceCm = static_cast<float>(Tolerance * MetresToUU);
		}
		if (Fields.TryGetNumberField(TEXT("tolerance_deg"), Tolerance) && Tolerance > 0.0)
		{
			Zone.ToleranceDeg = static_cast<float>(Tolerance);
		}
	}
	return true;
}

// -- The actor ----------------------------------------------------------------------------------------

ARammsGuidanceZones::ARammsGuidanceZones()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Its lines are in world space; nothing to trace against.
	Lines = CreateDefaultSubobject<ULineBatchComponent>(TEXT("Lines"));
	Lines->SetupAttachment(RootComponent);
	Lines->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Lines->SetGenerateOverlapEvents(false);
	Lines->SetCastShadow(false);
	Lines->bCalculateAccurateBounds = true;

	Effects = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Effects"));
	Effects->SetupAttachment(RootComponent);
	// Its vertices are built in the world, so it stays at the world's origin wherever the actor is.
	Effects->SetUsingAbsoluteLocation(true);
	Effects->SetUsingAbsoluteRotation(true);
	Effects->SetUsingAbsoluteScale(true);
	Effects->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Effects->SetGenerateOverlapEvents(false);
	Effects->SetCastShadow(false);
	Effects->bUseAsyncCooking = false;
	Effects->SetReceivesDecals(false);

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Glow(TEXT("/RammsUI/Materials/M_ZoneGlow.M_ZoneGlow"));
	EffectMaterial = Glow.Object;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Behind(TEXT("/RammsUI/Materials/M_ZoneGlowHidden.M_ZoneGlowHidden"));
	HiddenMaterial = Behind.Object;
}

void ARammsGuidanceZones::BeginPlay()
{
	Super::BeginPlay();
	Live.AddUnique(this);
}

void ARammsGuidanceZones::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Live.RemoveAllSwap([this](const TWeakObjectPtr<ARammsGuidanceZones>& Entry) { return !Entry.IsValid() || Entry.Get() == this; });
	Super::EndPlay(EndPlayReason);
}

void ARammsGuidanceZones::SetPanelZonesJson(const FString& PanelJson)
{
	// A panel without "zones" has none: every panel push replaces the last.
	ParseZones(PanelJson, PanelZones);
	Warned.Reset();
}

void ARammsGuidanceZones::SetStandaloneZonesJson(const FString& ZonesJson)
{
	ParseZones(ZonesJson, StandaloneZones);
	Warned.Reset();
}

TArray<FRammsGuidanceZone> ARammsGuidanceZones::GetZones() const
{
	TArray<FRammsGuidanceZone> All = PanelZones;
	All.Append(StandaloneZones);
	return All;
}

bool ARammsGuidanceZones::ResolveFrame(const FRammsGuidanceZone& Zone, FTransform& OutFrame) const
{
	OutFrame = FTransform::Identity;
	const UWorld* World = GetWorld();
	switch (Zone.Frame)
	{
		case ERammsZoneFrame::Robot:
			return true;

		case ERammsZoneFrame::Map:
		{
			for (TActorIterator<ARammsMapMesh> It(World); It; ++It)
			{
				It->GetMapToWorld(OutFrame);
				return true;
			}
			// No map: the map's frame is the robot's, as ARammsMapMesh takes it before a pose comes.
			return true;
		}

		case ERammsZoneFrame::Object:
		{
			for (const TWeakObjectPtr<ARammsDetectionWorldMarker>& Entry : ARammsDetectionWorldMarker::GetLiveMarkers())
			{
				const ARammsDetectionWorldMarker* Marker = Entry.Get();
				if (IsValid(Marker) && Marker->GetWorld() == World && Marker->GetDetection().InstanceId == Zone.InstanceId)
				{
					OutFrame = FTransform(Marker->GetActorQuat(), Marker->GetActorLocation());
					return true;
				}
			}
			const FString Key = Zone.ZoneId + TEXT("|") + Zone.InstanceId.ToString();
			if (!Warned.Contains(Key))
			{
				Warned.Add(Key);
				UE_LOG(LogRammsZones, Log, TEXT("Zone '%s' waits for a 3D box of '%s': not drawn until there is one."),
					*Zone.ZoneId, *Zone.InstanceId.ToString());
			}
			return false;
		}
	}
	return true;
}

bool ARammsGuidanceZones::ResolveZone(const FRammsGuidanceZone& Zone, FTransform& OutZone) const
{
	FTransform Frame;
	if (!ResolveFrame(Zone, Frame))
	{
		return false;
	}
	OutZone = FTransform(Zone.Rotation, Zone.Position) * Frame;
	if (Zone.Shape != ERammsZoneShape::Box)
	{
		// On the floor, turned about up only: a zone on a tilted box's frame still lies flat.
		FVector Location = OutZone.GetLocation();
		Location.Z = FloorLift;
		OutZone = FTransform(FRotator(0.0, OutZone.Rotator().Yaw, 0.0), Location);
	}
	return true;
}

bool ARammsGuidanceZones::ChairWithin(const FRammsGuidanceZone& Zone, const FTransform& ZoneWorld) const
{
	// The chair is base_link: the world's origin, facing +X.
	const FVector Target = ZoneWorld.GetLocation();
	const double  Distance = FVector2D(Target.X, Target.Y).Size();
	const double  Turn = FMath::Abs(FRotator::NormalizeAxis(ZoneWorld.Rotator().Yaw));
	return Distance <= Zone.ToleranceCm && Turn <= Zone.ToleranceDeg;
}

bool ARammsGuidanceZones::IsChairInPosition(const FString& ZoneId) const
{
	for (const FRammsGuidanceZone& Zone : GetZones())
	{
		FTransform ZoneWorld;
		if (Zone.ZoneId == ZoneId && Zone.Shape == ERammsZoneShape::ChairPose && ResolveZone(Zone, ZoneWorld))
		{
			return ChairWithin(Zone, ZoneWorld);
		}
	}
	return false;
}

bool ARammsGuidanceZones::GetZoneWorldTransform(const FString& ZoneId, FTransform& OutTransform) const
{
	for (const FRammsGuidanceZone& Zone : GetZones())
	{
		if (Zone.ZoneId == ZoneId)
		{
			return ResolveZone(Zone, OutTransform);
		}
	}
	return false;
}

FColor ARammsGuidanceZones::ColourOf(ERammsZoneState State) const
{
	switch (State)
	{
		case ERammsZoneState::Ok:
			return OkColour;
		case ERammsZoneState::Warning:
			return WarningColour;
		case ERammsZoneState::Avoid:
			return AvoidColour;
		default:
			return TargetColour;
	}
}

void ARammsGuidanceZones::GetLabels(TArray<FRammsGuidanceZoneLabel>& OutLabels) const
{
	if (!bDrawZones)
	{
		return;
	}
	const TArray<FRammsGuidanceZone> All = GetZones();
	for (int32 Index = 0; Index < All.Num(); ++Index)
	{
		const FRammsGuidanceZone& Zone = All[Index];
		FTransform				  ZoneWorld;
		if (Zone.Label.IsEmpty() || !ResolveZone(Zone, ZoneWorld))
		{
			continue;
		}
		ERammsZoneState State = Zone.State;
		if (Zone.Shape == ERammsZoneShape::ChairPose && ChairWithin(Zone, ZoneWorld))
		{
			State = ERammsZoneState::Ok;
		}
		FRammsGuidanceZoneLabel& Label = OutLabels.AddDefaulted_GetRef();
		Label.Key = FString::Printf(TEXT("zone:%d:%s"), Index, *Zone.ZoneId);
		Label.Text = Zone.Label;
		Label.Colour = FLinearColor(ColourOf(State));
		// Over a box, as a 3D box's label is; a little above a floor shape's middle.
		Label.WorldLocation = Zone.Shape == ERammsZoneShape::Box
			? ZoneWorld.GetLocation() + FVector(0.0, 0.0, Zone.Size.Z * 0.5 + 10.0)
			: ZoneWorld.GetLocation() + FVector(0.0, 0.0, 20.0);
	}
}

// -- Drawing ------------------------------------------------------------------------------------------

void ARammsGuidanceZones::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Lines)
	{
		return;
	}
	Lines->Flush();
	FRammsZoneMesh Mesh;
	FRammsZoneMesh Hidden;
	if (bDrawZones)
	{
		const UWorld* World = GetWorld();
		const double  Time = World ? World->GetRealTimeSeconds() : 0.0;
		for (const FRammsGuidanceZone& Zone : GetZones())
		{
			FTransform ZoneWorld;
			if (ResolveZone(Zone, ZoneWorld))
			{
				DrawZone(Zone, ZoneWorld, Time, Mesh, Hidden);
			}
		}
	}
	if (Effects)
	{
		// Small (a few hundred vertices a zone): made again each tick rather than updated in place, as
		// the number of zones and of rings in view changes.
		Effects->ClearAllMeshSections();
		if (Mesh.Vertices.Num() > 0)
		{
			Effects->CreateMeshSection_LinearColor(0, Mesh.Vertices, Mesh.Triangles, {}, {}, Mesh.Colours, {}, false);
			if (!EffectInstance || EffectInstance->Parent != EffectMaterial)
			{
				EffectInstance = UMaterialInstanceDynamic::Create(EffectMaterial, this);
			}
			EffectInstance->SetScalarParameterValue(TEXT("Intensity"), EffectIntensity);
			Effects->SetMaterial(0, EffectInstance);
		}
		if (Hidden.Vertices.Num() > 0 && HiddenMaterial)
		{
			Effects->CreateMeshSection_LinearColor(1, Hidden.Vertices, Hidden.Triangles, {}, {}, Hidden.Colours, {}, false);
			if (!HiddenInstance || HiddenInstance->Parent != HiddenMaterial)
			{
				HiddenInstance = UMaterialInstanceDynamic::Create(HiddenMaterial, this);
			}
			HiddenInstance->SetScalarParameterValue(TEXT("Intensity"), EffectIntensity);
			Effects->SetMaterial(1, HiddenInstance);
		}
	}
}

void ARammsGuidanceZones::DrawFloorRect(const FTransform& Centre, const FVector2D& Size, const FColor& Fill, const FColor& Line)
{
	const FVector2D Half = Size * 0.5;
	const FVector	Corners[4] = {
		  Centre.TransformPosition(FVector(Half.X, Half.Y, 0.0)),
		  Centre.TransformPosition(FVector(Half.X, -Half.Y, 0.0)),
		  Centre.TransformPosition(FVector(-Half.X, -Half.Y, 0.0)),
		  Centre.TransformPosition(FVector(-Half.X, Half.Y, 0.0)),
	};
	// Both windings, so the fill shows from above and below.
	const TArray<FVector> Verts = { Corners[0], Corners[1], Corners[2], Corners[3] };
	const TArray<int32>	  Indices = { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 };
	if (Fill.A > 0)
	{
		Lines->DrawMesh(Verts, Indices, Fill, SDPG_World, 0.0f);
	}
	for (int32 I = 0; I < 4; ++I)
	{
		DrawOutline(Corners[I], Corners[(I + 1) % 4], Line, LineThickness);
	}
}

void ARammsGuidanceZones::DrawOutline(const FVector& Start, const FVector& End, const FColor& Colour, float Thickness)
{
	Lines->DrawLine(Start, End, FLinearColor(Colour), bOutlinesThroughObjects ? SDPG_Foreground : SDPG_World, Thickness, 0.0f);
}

void ARammsGuidanceZones::DrawZone(const FRammsGuidanceZone& Zone, const FTransform& ZoneWorld, double Time, FRammsZoneMesh& Mesh,
	FRammsZoneMesh& Hidden)
{
	using namespace RammsGuidanceZones;

	ERammsZoneState State = Zone.State;
	if (Zone.Shape == ERammsZoneShape::ChairPose && ChairWithin(Zone, ZoneWorld))
	{
		State = ERammsZoneState::Ok;
	}
	const FColor Base = ColourOf(State);
	// Somewhere still to get to pulses; somewhere reached holds still.
	const float Pulse = (State == ERammsZoneState::Ok || PulseRate <= 0.0f)
		? 0.5f
		: 0.5f + 0.5f * FMath::Sin(static_cast<float>(Time) * 2.0f * UE_PI * PulseRate);
	const FColor Fill = WithAlpha(Base, FillOpacity + PulseOpacity * Pulse);
	const FColor Line = WithAlpha(Base, 1.0f);

	switch (Zone.Shape)
	{
		case ERammsZoneShape::Area:
		{
			const FVector2D Size = Zone.Size.X > 0.0 && Zone.Size.Y > 0.0 ? FVector2D(Zone.Size.X, Zone.Size.Y) : FVector2D(60.0, 60.0);
			if (bEffects && EffectMaterial)
			{
				BuildEffects(Mesh, Hidden, ZoneWorld, Size, Base, State == ERammsZoneState::Ok, false, Time);
			}
			else
			{
				DrawFloorRect(ZoneWorld, Size, Fill, Line);
			}
			break;
		}

		case ERammsZoneShape::Box:
		{
			const FVector Extent = (Zone.Size.X > 0.0 ? Zone.Size : FVector(40.0)) * 0.5;
			Lines->DrawSolidBox(FBox(-Extent, Extent), FTransform(ZoneWorld.GetRotation(), ZoneWorld.GetLocation()), Fill, SDPG_World, 0.0f);
			Lines->DrawBox(ZoneWorld.GetLocation(), Extent, ZoneWorld.GetRotation(), FLinearColor(Line), 0.0f,
				bOutlinesThroughObjects ? SDPG_Foreground : SDPG_World, LineThickness);
			break;
		}

		case ERammsZoneShape::ChairPose:
		{
			// The chair's footprint about its base_link at the target, and an arrow the way it faces.
			const FVector2D Size = Zone.Size.X > 0.0 && Zone.Size.Y > 0.0 ? FVector2D(Zone.Size.X, Zone.Size.Y) : ChairFootprintSize;
			const FTransform Footprint(FQuat::Identity, FVector(ChairFootprintOffset.X, ChairFootprintOffset.Y, 0.0));
			if (bEffects && EffectMaterial)
			{
				BuildEffects(Mesh, Hidden, Footprint * ZoneWorld, Size, Base, State == ERammsZoneState::Ok, true, Time);
				break;
			}
			DrawFloorRect(Footprint * ZoneWorld, Size, Fill, Line);

			// An arrowhead off the middle of the front edge, filled, and the front edge drawn heavier:
			// which way to face reads even when the footprint is mostly under the chair.
			const FTransform Placed = Footprint * ZoneWorld;
			const FVector	 Forward = Placed.GetRotation().GetForwardVector();
			const FVector	 Right = Placed.GetRotation().GetRightVector();
			const FVector	 Front = Placed.GetLocation() + Forward * (Size.X * 0.5);
			const double	 Head = FMath::Clamp(Size.Y * 0.3, 10.0, 30.0);
			const FVector	 Tip = Front + Forward * Head;
			const FVector	 Left = Front - Right * Head;
			const FVector	 RightCorner = Front + Right * Head;
			Lines->DrawMesh({ Tip, Left, RightCorner }, { 0, 1, 2, 0, 2, 1 }, WithAlpha(Base, FMath::Min(1.0f, FillOpacity + PulseOpacity + 0.3f)), SDPG_World, 0.0f);
			DrawOutline(Left, Tip, Line, LineThickness);
			DrawOutline(RightCorner, Tip, Line, LineThickness);
			DrawOutline(Front - Right * (Size.Y * 0.5), Front + Right * (Size.Y * 0.5), Line, LineThickness * 2.0f);
			break;
		}
	}
}

void ARammsGuidanceZones::BuildEffects(FRammsZoneMesh& Mesh, FRammsZoneMesh& Hidden, const FTransform& Centre,
	const FVector2D& Size, const FColor& Base, bool bReached, bool bChair, double Time) const
{
	const FLinearColor Colour(Base);
	const auto		   Tint = [&Colour](float Alpha) { return FLinearColor(Colour.R, Colour.G, Colour.B, FMath::Clamp(Alpha, 0.0f, 1.0f)); };
	const FVector	   Up = FVector::UpVector;
	const FVector	   Forward = Centre.GetRotation().GetForwardVector();
	const FVector	   Right = Centre.GetRotation().GetRightVector();
	const FVector	   Middle = Centre.GetLocation();
	const FVector2D	   Half = Size * 0.5;
	const float		   Height = bChair ? ChairWallHeight : AreaWallHeight;

	// A slow breath while it is still to be reached; steady and a little brighter once it is.
	const float Breath = bReached ? 1.15f : 0.8f + 0.2f * FMath::Sin(static_cast<float>(Time) * 2.0f * UE_PI * FMath::Max(PulseRate, 0.01f));

	// The edge, going round: front left, front right, back right, back left.
	const FVector Corners[4] = {
		Middle + Forward * Half.X - Right * Half.Y,
		Middle + Forward * Half.X + Right * Half.Y,
		Middle - Forward * Half.X + Right * Half.Y,
		Middle - Forward * Half.X - Right * Half.Y,
	};

	// The floor: faint in the middle, brightening into a band along the edge.
	const double  Band = FMath::Min(14.0, FMath::Min(Half.X, Half.Y) * 0.4);
	const FVector Inner[4] = {
		Middle + Forward * (Half.X - Band) - Right * (Half.Y - Band),
		Middle + Forward * (Half.X - Band) + Right * (Half.Y - Band),
		Middle - Forward * (Half.X - Band) + Right * (Half.Y - Band),
		Middle - Forward * (Half.X - Band) - Right * (Half.Y - Band),
	};
	const FLinearColor Centre_ = Tint(0.16f * Breath);
	const FLinearColor EdgeIn = Tint(0.22f * Breath);
	const FLinearColor EdgeOut = Tint(0.8f * Breath);
	Mesh.Quad(Inner[0], Inner[1], Inner[2], Inner[3], Centre_, Centre_, Centre_, Centre_);
	for (int32 I = 0; I < 4; ++I)
	{
		const int32 J = (I + 1) % 4;
		Mesh.Quad(Corners[I], Corners[J], Inner[J], Inner[I], EdgeOut, EdgeOut, EdgeIn, EdgeIn);
	}

	// A soft halo on the floor just outside the edge.
	const double  Halo = 12.0;
	const FVector Outer[4] = {
		Middle + Forward * (Half.X + Halo) - Right * (Half.Y + Halo),
		Middle + Forward * (Half.X + Halo) + Right * (Half.Y + Halo),
		Middle - Forward * (Half.X + Halo) + Right * (Half.Y + Halo),
		Middle - Forward * (Half.X + Halo) - Right * (Half.Y + Halo),
	};
	const FLinearColor HaloIn = Tint(0.35f * Breath);
	const FLinearColor HaloOut = Tint(0.0f);
	for (int32 I = 0; I < 4; ++I)
	{
		const int32 J = (I + 1) % 4;
		Mesh.Quad(Outer[I], Outer[J], Corners[J], Corners[I], HaloOut, HaloOut, HaloIn, HaloIn);
	}

	// The outline: a solid strip on the floor, the front of a chair target wider. Where something is in
	// front of it, Hidden draws it again, dashed and faint, and only there (M_ZoneGlowHidden).
	{
		const float	  OutlineLift = 0.6f;
		const float	  Dash = 9.0f;
		const float	  Gap = 7.0f;
		for (int32 I = 0; I < 4; ++I)
		{
			const int32	  J = (I + 1) % 4;
			const float	  Width = (bChair && I == 0) ? OutlineWidth * 1.5f : OutlineWidth;
			const FVector A = Corners[I] + Up * OutlineLift;
			const FVector B = Corners[J] + Up * OutlineLift;
			Mesh.Strip(A, B, Width, Tint(1.0f));
			if (bShowHiddenOutline && HiddenMaterial)
			{
				const double  Length = FVector::Dist(A, B);
				const FVector Along = (B - A).GetSafeNormal();
				for (double From = 0.0; From < Length; From += Dash + Gap)
				{
					Hidden.Strip(A + Along * From, A + Along * FMath::Min(From + Dash, Length), Width * 0.8f, Tint(HiddenOpacity));
				}
			}
		}
	}

	// Corners: bright brackets along both edges.
	const double Arm = FMath::Min(22.0, FMath::Min(Size.X, Size.Y) * 0.3);
	const float Lift = 0.4f;
	for (int32 I = 0; I < 4; ++I)
	{
		const FVector Corner = Corners[I] + Up * Lift;
		const FVector ToNext = (Corners[(I + 1) % 4] - Corners[I]).GetSafeNormal();
		const FVector ToPrev = (Corners[(I + 3) % 4] - Corners[I]).GetSafeNormal();
		const FVector Inward = (ToNext + ToPrev).GetSafeNormal() * 2.5;
		Mesh.Strip(Corner + Inward, Corner + Inward + ToNext * Arm, 5.0f, Tint(0.95f));
		Mesh.Strip(Corner + Inward, Corner + Inward + ToPrev * Arm, 5.0f, Tint(0.95f));
	}

	// The wall: a curtain of light round the edge, fading upward, and a beam up each corner.
	const FLinearColor Foot = Tint(WallOpacity * Breath);
	const FLinearColor Top = Tint(0.0f);
	for (int32 I = 0; I < 4; ++I)
	{
		const int32 J = (I + 1) % 4;
		Mesh.Quad(Corners[I], Corners[J], Corners[J] + Up * Height, Corners[I] + Up * Height, Foot, Foot, Top, Top);
	}
	const float	  BeamHeight = Height * 1.35f;
	const FLinearColor BeamFoot = Tint(0.9f * Breath);
	for (int32 I = 0; I < 4; ++I)
	{
		// Two crossed blades, so it reads as a beam from any side.
		const FVector Corner = Corners[I];
		for (const FVector& Across : { (Forward + Right) * 1.8, (Forward - Right) * 1.8 })
		{
			Mesh.Quad(Corner - Across, Corner + Across, Corner + Across + Up * BeamHeight, Corner - Across + Up * BeamHeight,
				BeamFoot, BeamFoot, Top, Top);
		}
	}

	if (bReached)
	{
		return;
	}

	// Rings rising up the wall, fading as they go.
	const float RingHeight = 4.0f;
	for (int32 Ring = 0; Ring < RingCount; ++Ring)
	{
		const float Phase = FMath::Frac(static_cast<float>(Time) / RingPeriod + static_cast<float>(Ring) / RingCount);
		const float Alpha = (1.0f - Phase) * FMath::Min(1.0f, Phase * 6.0f);
		const FVector Bottom = Up * (Phase * Height);
		const FLinearColor Glow = Tint(Alpha);
		for (int32 I = 0; I < 4; ++I)
		{
			const int32 J = (I + 1) % 4;
			Mesh.Quad(Corners[I] + Bottom, Corners[J] + Bottom, Corners[J] + Bottom + Up * RingHeight,
				Corners[I] + Bottom + Up * RingHeight, Glow, Glow, Glow, Glow);
		}
	}

	// A chair target: chevrons off the middle of its front, lit in a wave running the way to face.
	if (bChair)
	{
		const FVector Front = Middle + Forward * Half.X + Up * Lift;
		const float	  Wing = FMath::Clamp(static_cast<float>(Half.Y) * 0.45f, 10.0f, 22.0f);
		for (int32 Index = 0; Index < ChevronCount; ++Index)
		{
			const float Phase = FMath::Frac(static_cast<float>(Time) / ChevronPeriod - static_cast<float>(Index) / FMath::Max(ChevronCount, 1));
			const float Alpha = 0.25f + 0.7f * FMath::Square(FMath::Max(0.0f, FMath::Cos(Phase * 2.0f * UE_PI)));
			const FVector Tip = Front + Forward * (14.0f + Index * 15.0f + Wing * 0.6f);
			const FVector Back = Tip - Forward * (Wing * 0.6f);
			Mesh.Strip(Back - Right * Wing, Tip, 5.0f, Tint(Alpha));
			Mesh.Strip(Back + Right * Wing, Tip, 5.0f, Tint(Alpha));
		}
	}
}

// -- The subsystem ------------------------------------------------------------------------------------

bool URammsGuidanceZonesSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)
		&& Super::ShouldCreateSubsystem(Outer);
}

void URammsGuidanceZonesSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->OnPanelJson.AddUniqueDynamic(this, &URammsGuidanceZonesSubsystem::HandlePanelJson);
		Bridge->OnGuidanceZonesJson.AddUniqueDynamic(this, &URammsGuidanceZonesSubsystem::HandleZonesJson);
		// Whatever is up already (a panel pushed before this world began).
		if (!Bridge->GetLastPanelJson().IsEmpty())
		{
			HandlePanelJson(Bridge->GetLastPanelJson());
		}
		if (!Bridge->GetLastGuidanceZonesJson().IsEmpty())
		{
			HandleZonesJson(Bridge->GetLastGuidanceZonesJson());
		}
	}
}

void URammsGuidanceZonesSubsystem::Deinitialize()
{
	if (URammsBridgeSubsystem* Bridge = GEngine ? GEngine->GetEngineSubsystem<URammsBridgeSubsystem>() : nullptr)
	{
		Bridge->OnPanelJson.RemoveDynamic(this, &URammsGuidanceZonesSubsystem::HandlePanelJson);
		Bridge->OnGuidanceZonesJson.RemoveDynamic(this, &URammsGuidanceZonesSubsystem::HandleZonesJson);
	}
	Super::Deinitialize();
}

ARammsGuidanceZones* URammsGuidanceZonesSubsystem::EnsureZones()
{
	if (Zones.IsValid())
	{
		return Zones.Get();
	}
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return nullptr;
	}
	// One placed in the level sets the look; otherwise one with the defaults.
	for (TActorIterator<ARammsGuidanceZones> It(World); It; ++It)
	{
		Zones = *It;
		return Zones.Get();
	}
	FActorSpawnParameters Params;
	Params.Name = TEXT("RammsGuidanceZones");
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Zones = World->SpawnActor<ARammsGuidanceZones>(Params);
	return Zones.Get();
}

void URammsGuidanceZonesSubsystem::HandlePanelJson(const FString& PanelJson)
{
	if (ARammsGuidanceZones* Actor = EnsureZones())
	{
		Actor->SetPanelZonesJson(PanelJson);
	}
}

void URammsGuidanceZonesSubsystem::HandleZonesJson(const FString& ZonesJson)
{
	if (ARammsGuidanceZones* Actor = EnsureZones())
	{
		Actor->SetStandaloneZonesJson(ZonesJson);
	}
}
