// Copyright Epic Games, Inc. All Rights Reserved.

#include "RammsThemePreviewRobot.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

bool URammsThemePreviewRobot::Load(const FString& Path, FString& Error)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		Error = FString::Printf(TEXT("cannot read %s"), *Path);
		return false;
	}
	TSharedPtr<FJsonObject>	  Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->HasTypedField<EJson::String>(TEXT("format")) || Root->GetStringField(TEXT("format")) != Format)
	{
		Error = FString::Printf(TEXT("%s is not a %s file"), *Path, Format);
		return false;
	}
	const TSharedPtr<FJsonObject>* SurfaceJson = nullptr;
	FRammsControlSurface		   Read;
	if (!Root->TryGetObjectField(TEXT("surface"), SurfaceJson)
		|| !FJsonObjectConverter::JsonObjectToUStruct((*SurfaceJson).ToSharedRef(), &Read))
	{
		Error = FString::Printf(TEXT("%s has no surface"), *Path);
		return false;
	}
	Surface = MoveTemp(Read);
	Values.Reset();
	Texts.Reset();
	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (Root->TryGetObjectField(TEXT("values"), Obj))
	{
		for (const auto& Pair : (*Obj)->Values)
		{
			double Number = 0.0;
			if (Pair.Value->TryGetNumber(Number))
			{
				Values.Add(FName(*Pair.Key), static_cast<float>(Number));
			}
		}
	}
	if (Root->TryGetObjectField(TEXT("texts"), Obj))
	{
		for (const auto& Pair : (*Obj)->Values)
		{
			FString Words;
			if (Pair.Value->TryGetString(Words))
			{
				Texts.Add(FName(*Pair.Key), Words);
			}
		}
	}
	LoadedFrom = Path;
	return true;
}

FString URammsThemePreviewRobot::Capture(UObject* Source)
{
	const FRammsControlSurface Described = IRammsControlSurfaceProvider::Execute_GetControlSurface(Source);
	TSharedRef<FJsonObject>	   Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), Format);
	TSharedRef<FJsonObject> SurfaceJson = MakeShared<FJsonObject>();
	FJsonObjectConverter::UStructToJsonObject(FRammsControlSurface::StaticStruct(), &Described, SurfaceJson);
	Root->SetObjectField(TEXT("surface"), SurfaceJson);
	TSharedRef<FJsonObject> ValuesJson = MakeShared<FJsonObject>();
	TSharedRef<FJsonObject> TextsJson = MakeShared<FJsonObject>();
	for (const FRammsControlAxis& Axis : Described.Axes)
	{
		if (Axis.IsText())
		{
			FText Words;
			if (IRammsControlSink::Execute_GetAxisText(Source, Axis.Id, Words))
			{
				TextsJson->SetStringField(Axis.Id.ToString(), Words.ToString());
			}
			continue;
		}
		float		Target = 0.0f;
		const float Value = IRammsControlSink::Execute_GetAxisTarget(Source, Axis.Id, Target) ? Target : IRammsControlSink::Execute_GetAxisValue(Source, Axis.Id);
		ValuesJson->SetNumberField(Axis.Id.ToString(), Value);
	}
	Root->SetObjectField(TEXT("values"), ValuesJson);
	Root->SetObjectField(TEXT("texts"), TextsJson);
	FString					  Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	return Out;
}

void URammsThemePreviewRobot::MakeSample()
{
	Surface = FRammsControlSurface();
	Surface.RobotName = FText::FromString(TEXT("Sample Robot"));
	Values.Reset();
	Texts.Reset();
	int32	   Order = 0;
	const auto Add = [this, &Order](const TCHAR* Id, const TCHAR* Group, const TCHAR* Name, ERammsControlKind Kind, TFunctionRef<void(FRammsControlAxis&)> More) {
		FRammsControlAxis Axis;
		Axis.Id = FName(Id);
		Axis.Group = FName(Group);
		Axis.DisplayName = FText::FromString(Name);
		Axis.Kind = Kind;
		Axis.Order = Order++;
		More(Axis);
		Surface.Add(Axis);
	};
	const auto Labels = [](std::initializer_list<const TCHAR*> Words) {
		TArray<FText> Out;
		for (const TCHAR* Word : Words)
		{
			Out.Add(FText::FromString(Word));
		}
		return Out;
	};
	Add(TEXT("drive.mode"), TEXT("Drive"), TEXT("Drive mode"), ERammsControlKind::Enum, [&](FRammsControlAxis& A) { A.EnumLabels = Labels({ TEXT("Slow"), TEXT("Normal"), TEXT("Fast") }); A.Range = FVector2D(0, 2); });
	Add(TEXT("drive.forward"), TEXT("Drive"), TEXT("Forward"), ERammsControlKind::Continuous, [](FRammsControlAxis& A) { A.PairedAxis = FName(TEXT("drive.turn")); A.bReadback = false; });
	Add(TEXT("drive.turn"), TEXT("Drive"), TEXT("Turn"), ERammsControlKind::Continuous, [](FRammsControlAxis& A) { A.PairedAxis = FName(TEXT("drive.forward")); A.bReadback = false; });
	Add(TEXT("drive.assist"), TEXT("Drive"), TEXT("Assist"), ERammsControlKind::Enum, [&](FRammsControlAxis& A) { A.EnumLabels = Labels({ TEXT("Off"), TEXT("On") }); A.Range = FVector2D(0, 1); });
	Add(TEXT("drive.status"), TEXT("Drive"), TEXT("Status"), ERammsControlKind::Text, [](FRammsControlAxis&) {});
	Add(TEXT("seat.height"), TEXT("Seat"), TEXT("Seat height"), ERammsControlKind::Position, [](FRammsControlAxis& A) { A.Units = ERammsControlUnits::Centimeters; A.Range = FVector2D(0, 30); });
	Add(TEXT("seat.tilt"), TEXT("Seat"), TEXT("Tilt"), ERammsControlKind::Position, [](FRammsControlAxis& A) { A.Units = ERammsControlUnits::Degrees; A.Range = FVector2D(-10, 30); });
	Add(TEXT("seat.load"), TEXT("Seat"), TEXT("Load"), ERammsControlKind::Continuous, [](FRammsControlAxis& A) { A.bReadOnly = true; A.Range = FVector2D(0, 1); });
	Add(TEXT("safety.state"), TEXT("Safety"), TEXT("Stop state"), ERammsControlKind::Enum, [&](FRammsControlAxis& A) { A.bReadOnly = true; A.EnumLabels = Labels({ TEXT("Running"), TEXT("E-stop"), TEXT("No power"), TEXT("Both") }); A.Range = FVector2D(0, 3); });
	Add(TEXT("safety.estop"), TEXT("Safety"), TEXT("E-stop"), ERammsControlKind::Action, [](FRammsControlAxis&) {});
	Add(TEXT("safety.reset"), TEXT("Safety"), TEXT("Reset"), ERammsControlKind::Action, [](FRammsControlAxis&) {});
	Values.Add(FName(TEXT("drive.mode")), 1.0f);
	Values.Add(FName(TEXT("seat.height")), 12.0f);
	Values.Add(FName(TEXT("seat.tilt")), 5.0f);
	Values.Add(FName(TEXT("seat.load")), 0.4f);
	Texts.Add(FName(TEXT("drive.status")), TEXT("Ready"));
	LoadedFrom = TEXT("(built-in sample)");
}

bool URammsThemePreviewRobot::SetAxis_Implementation(FName Id, float Value, ERammsControlSource)
{
	const FRammsControlAxis* Axis = Surface.Find(Id);
	if (!Axis || Axis->bReadOnly)
	{
		return false;
	}
	Values.Add(Id, Axis->Clamp(Value));
	return true;
}

bool URammsThemePreviewRobot::TriggerAction_Implementation(FName Id, ERammsControlSource)
{
	const FRammsControlAxis* Axis = Surface.Find(Id);
	if (!Axis)
	{
		return false;
	}
	if (Axis->Kind == ERammsControlKind::Enum && Axis->EnumLabels.Num() > 0)
	{
		const int32 Next = (FMath::RoundToInt(Values.FindRef(Id)) + 1) % Axis->EnumLabels.Num();
		Values.Add(Id, static_cast<float>(Next));
	}
	return true;
}

bool URammsThemePreviewRobot::ReleaseAxis_Implementation(FName Id, ERammsControlSource)
{
	const FRammsControlAxis* Axis = Surface.Find(Id);
	if (Axis && Axis->Kind == ERammsControlKind::Continuous)
	{
		Values.Add(Id, Axis->DefaultValue);
	}
	return Axis != nullptr;
}

float URammsThemePreviewRobot::GetAxisValue_Implementation(FName Id) const
{
	if (const float* Value = Values.Find(Id))
	{
		return *Value;
	}
	const FRammsControlAxis* Axis = Surface.Find(Id);
	return Axis ? Axis->DefaultValue : 0.0f;
}

bool URammsThemePreviewRobot::GetAxisTarget_Implementation(FName Id, float& OutTarget) const
{
	const FRammsControlAxis* Axis = Surface.Find(Id);
	if (!Axis || Axis->bReadOnly || !Values.Contains(Id))
	{
		return false;
	}
	OutTarget = Values.FindRef(Id);
	return true;
}

bool URammsThemePreviewRobot::GetAxisText_Implementation(FName Id, FText& OutText) const
{
	if (const FString* Words = Texts.Find(Id))
	{
		OutText = FText::FromString(*Words);
		return true;
	}
	return false;
}
