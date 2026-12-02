// RammsInteractionPanelBase.cpp

#include "UI/RammsInteractionPanelBase.h"

#include "Algo/Compare.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/RichTextBlock.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "RammsBridgeSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "RammsInteractionPanel"

namespace RammsInteractionPanelPrivate
{
	/**
	 * A JSON value as text that is the same for the same content: object keys sorted, no spacing.
	 * Two payloads that differ only in key order or whitespace are the same panel to the operator.
	 */
	FString KeyOf(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return TEXT("null");
		}
		switch (Value->Type)
		{
			case EJson::Object:
			{
				TArray<TPair<FString, FString>> Fields;
				for (const auto& Field : Value->AsObject()->Values)
				{
					Fields.Emplace(FString(Field.Key), KeyOf(Field.Value));
				}
				Fields.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Key < B.Key; });
				FString Out = TEXT("{");
				for (const TPair<FString, FString>& Field : Fields)
				{
					Out += TEXT("\"") + Field.Key.ReplaceCharWithEscapedChar() + TEXT("\":") + Field.Value + TEXT(",");
				}
				return Out + TEXT("}");
			}
			case EJson::Array:
			{
				FString Out = TEXT("[");
				for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
				{
					Out += KeyOf(Item) + TEXT(",");
				}
				return Out + TEXT("]");
			}
			case EJson::String:
				return TEXT("\"") + Value->AsString().ReplaceCharWithEscapedChar() + TEXT("\"");
			case EJson::Number:
				return FString::Printf(TEXT("%.17g"), Value->AsNumber());
			case EJson::Boolean:
				return Value->AsBool() ? TEXT("true") : TEXT("false");
			default:
				return TEXT("null");
		}
	}
} // namespace RammsInteractionPanelPrivate

URammsInteractionPanelBase::URammsInteractionPanelBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ButtonClass = TSoftClassPtr<UUserWidget>(FSoftObjectPath(TEXT("/RammsUI/UI/Widgets/RAMMS_Button.RAMMS_Button_C")));
	// What RAMMS_Panel's graph wrapped them in before this class did the work.
	TitleFormat = FText::FromString(TEXT("<body-md-light>{title}</>"));
	MessageFormat = FText::FromString(TEXT("<body-sm-light>{content}</>"));
}

bool URammsInteractionPanelBase::ApplyPanelJson(const FString& PanelJson)
{
	using namespace RammsInteractionPanelPrivate;

	TSharedPtr<FJsonObject>			 Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(PanelJson);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return false;
	}
	const FString PanelKey = KeyOf(MakeShared<FJsonValueObject>(Root));
	// Case-sensitive throughout: FString's == ignores case, and "OK" and "ok" are different labels
	// (or button ids) that must not be taken for the panel, text or button already up.
	if (bShowingPanel && PanelKey.Equals(ShownPanelKey, ESearchCase::CaseSensitive))
	{
		return false; // the panel that is up, sent again
	}
	const bool bFirst = !bShowingPanel;
	bShowingPanel = true;
	ShownPanelKey = PanelKey;

	// Texts, each only when it changed: setting a rich text block lays it out again.
	FString Title, Message;
	Root->TryGetStringField(TEXT("title"), Title);
	Root->TryGetStringField(TEXT("message"), Message);
	if (bFirst || !Title.Equals(ShownTitle, ESearchCase::CaseSensitive))
	{
		ShownTitle = Title;
		if (TXT_Name)
		{
			TXT_Name->SetText(FText::FormatNamed(TitleFormat, TEXT("title"), FText::FromString(Title)));
			++TextUpdates;
		}
	}
	if (bFirst || !Message.Equals(ShownMessage, ESearchCase::CaseSensitive))
	{
		ShownMessage = Message;
		if (TXT_Message)
		{
			TXT_Message->SetText(FText::FormatNamed(MessageFormat, TEXT("content"), FText::FromString(Message)));
			++TextUpdates;
		}
		if (SCROLL_Message)
		{
			SCROLL_Message->ScrollToStart(); // a new message is read from its start
		}
	}

	// Progress: present only when the key is (USER_INPUT_JSON_SCHEMA.md 6.1), pct on either scale.
	const TSharedPtr<FJsonObject>* Progress = nullptr;
	const bool bProgress = Root->TryGetObjectField(TEXT("progress"), Progress) && Progress && Progress->IsValid();
	double	   Pct = 0.0;
	if (bProgress)
	{
		(*Progress)->TryGetNumberField(TEXT("pct"), Pct);
	}
	if (ProgressBar)
	{
		if (bFirst || bProgress != bShownProgress)
		{
			ProgressBar->SetVisibility(bProgress ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		}
		const float Fraction = bProgress ? URammsBridgeSubsystem::PanelProgressFraction(static_cast<float>(Pct)) : 0.0f;
		if (Fraction != ShownFraction)
		{
			SetProgressPercent(Fraction);
			ShownFraction = Fraction;
		}
	}
	bShownProgress = bProgress;

	// Buttons: a widget per button that is new; one whose JSON is unchanged keeps its widget.
	TArray<TSharedPtr<FJsonObject>> NewJson;
	TArray<FString>					NewKeys;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->TryGetArrayField(TEXT("buttons"), Items) && Items)
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			if (Item.IsValid() && Item->Type == EJson::Object)
			{
				NewJson.Add(Item->AsObject());
				NewKeys.Add(KeyOf(Item));
			}
		}
	}
	const bool bSameKeys = NewKeys.Num() == ButtonKeys.Num()
		&& Algo::Compare(NewKeys, ButtonKeys, [](const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); });
	if (bFirst || !bSameKeys)
	{
		TArray<TObjectPtr<UUserWidget>> Old = MoveTemp(Buttons);
		TArray<FString>					OldKeys = MoveTemp(ButtonKeys);
		TArray<float>					OldWidths = MoveTemp(LabelWidths);
		Buttons.Reset();
		ButtonKeys.Reset();
		LabelWidths.Reset();
		for (int32 Index = 0; Index < NewJson.Num(); ++Index)
		{
			UUserWidget* Button = nullptr;
			float		 Width = 0.0f;
			const int32	 Reuse = OldKeys.IndexOfByPredicate([&Key = NewKeys[Index]](const FString& OldKey) {
				 return OldKey.Equals(Key, ESearchCase::CaseSensitive);
			 });
			if (Reuse != INDEX_NONE)
			{
				Button = Old[Reuse];
				Width = OldWidths[Reuse];
				Old.RemoveAt(Reuse);
				OldKeys.RemoveAt(Reuse);
				OldWidths.RemoveAt(Reuse);
			}
			else
			{
				Button = CreateButton(NewJson[Index]); // its label is measured once Slate has laid it out
			}
			if (Button)
			{
				Buttons.Add(Button);
				ButtonKeys.Add(NewKeys[Index]);
				LabelWidths.Add(Width);
			}
		}
		for (UUserWidget* Gone : Old)
		{
			if (Gone)
			{
				Gone->RemoveFromParent();
			}
		}
		MeasureFrames = 0;
		LayoutButtons(true);
	}
	return true;
}

UUserWidget* URammsInteractionPanelBase::CreateButton(const TSharedPtr<FJsonObject>& ButtonJson)
{
	UClass* Class = ButtonClass.LoadSynchronous();
	if (!Class)
	{
		return nullptr;
	}
	UUserWidget* Button = CreateWidget<UUserWidget>(this, Class);
	if (!Button)
	{
		return nullptr;
	}
	// Before the button is constructed, so its PreConstruct styles it from the right button.
	if (FStructProperty* Property = FindFProperty<FStructProperty>(Class, ButtonStructVariable))
	{
		FJsonObjectConverter::JsonObjectToUStruct(ButtonJson.ToSharedRef(), Property->Struct, Property->ContainerPtrToValuePtr<void>(Button));
	}
	++ButtonsCreated;
	return Button;
}

float URammsInteractionPanelBase::MeasuredLabelWidth(UUserWidget* Button) const
{
	// The label's own size, from Slate's last layout pass: the scale box around it scales it when it
	// is drawn, not when it is measured.
	if (UWidget* Label = Button ? Button->GetWidgetFromName(ButtonLabelWidget) : nullptr)
	{
		return static_cast<float>(Label->GetDesiredSize().X);
	}
	return 0.0f;
}

bool URammsInteractionPanelBase::MeasureLabels()
{
	bool bAllMeasured = true;
	for (int32 Index = 0; Index < Buttons.Num(); ++Index)
	{
		if (LabelWidths[Index] <= 0.0f)
		{
			LabelWidths[Index] = MeasuredLabelWidth(Buttons[Index]);
			bAllMeasured &= LabelWidths[Index] > 0.0f;
		}
	}
	return bAllMeasured;
}

float URammsInteractionPanelBase::ButtonAreaWidth() const
{
	if (BOX_Commands)
	{
		const float Width = static_cast<float>(BOX_Commands->GetCachedGeometry().GetLocalSize().X);
		if (Width > 1.0f)
		{
			return Width;
		}
	}
	return FallbackButtonAreaWidth;
}

bool URammsInteractionPanelBase::RowFits(float Width, int32 First, int32 Count, float Scale) const
{
	// Count equal buttons side by side, each with room for its label at Scale.
	const float Each = (Width - ButtonGap * (Count - 1)) / Count;
	for (int32 Index = First; Index < First + Count; ++Index)
	{
		if (Each + 0.5f < FMath::Max(MinButtonWidth, LabelWidths[Index] * Scale + ButtonLabelMargin))
		{
			return false;
		}
	}
	return true;
}

TArray<int32> URammsInteractionPanelBase::PackRows(float Width, float Scale) const
{
	const int32 Count = Buttons.Num();
	// In order, as many to a row as fit. A long label can then have a row of its own without taking the
	// short ones' neighbours away.
	TArray<int32> Sizes;
	for (int32 First = 0; First < Count;)
	{
		int32 Size = 1;
		while (First + Size < Count && Size < MaxButtonsPerRow && RowFits(Width, First, Size + 1, Scale))
		{
			++Size;
		}
		Sizes.Add(Size);
		First += Size;
	}
	// As many rows, but even (the longer first: 5 in two rows are 3 and 2), when they fit that way too.
	const int32	  Rows = Sizes.Num();
	TArray<int32> Even;
	bool		  bEvenFits = true;
	for (int32 Row = 0, First = 0; Row < Rows; ++Row)
	{
		const int32 Size = Count / Rows + (Row < Count % Rows ? 1 : 0);
		bEvenFits &= Size <= MaxButtonsPerRow && RowFits(Width, First, Size, Scale);
		Even.Add(Size);
		First += Size;
	}
	return bEvenFits ? Even : Sizes;
}

TArray<int32> URammsInteractionPanelBase::ChooseRows(float Width) const
{
	if (Buttons.Num() == 0)
	{
		return {};
	}
	TArray<int32> Sizes = PackRows(Width, MinLabelScale);
	if (Sizes.Num() > MaxButtonRows && CrowdedLabelScale < MinLabelScale)
	{
		// Too many rows leave the message no room: smaller labels, if that takes fewer rows.
		TArray<int32> Crowded = PackRows(Width, CrowdedLabelScale);
		if (Crowded.Num() < Sizes.Num())
		{
			Sizes = MoveTemp(Crowded);
		}
	}
	return Sizes;
}

void URammsInteractionPanelBase::LayoutButtons(bool bForce)
{
	if (!BOX_Commands || !WidgetTree)
	{
		return;
	}
	const float			Width = ButtonAreaWidth();
	const TArray<int32> Sizes = ChooseRows(Width);
	LaidOutWidth = Width;
	if (!bForce && Sizes == RowSizes)
	{
		ApplyLabelScale(Width); // the same rows; the room in them may differ
		return;
	}
	RowSizes = Sizes;

	if (!ButtonRows)
	{
		ButtonRows = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ButtonRows"));
		UPanelSlot* RowsSlot = BOX_Commands->AddChild(ButtonRows);
		if (UHorizontalBoxSlot* AsHorizontal = Cast<UHorizontalBoxSlot>(RowsSlot))
		{
			AsHorizontal->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		else if (UVerticalBoxSlot* AsVertical = Cast<UVerticalBoxSlot>(RowsSlot))
		{
			AsVertical->SetHorizontalAlignment(HAlign_Fill);
		}
	}
	for (UUserWidget* Button : Buttons)
	{
		Button->RemoveFromParent();
	}
	ButtonRows->ClearChildren();

	int32 First = 0;
	for (int32 Row = 0; Row < Sizes.Num(); ++Row)
	{
		UHorizontalBox* RowBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
		if (UVerticalBoxSlot* RowSlot = ButtonRows->AddChildToVerticalBox(RowBox))
		{
			RowSlot->SetPadding(FMargin(0.0f, Row > 0 ? RowGap : 0.0f, 0.0f, 0.0f));
			RowSlot->SetHorizontalAlignment(HAlign_Fill);
		}
		for (int32 Index = First; Index < First + Sizes[Row]; ++Index)
		{
			if (UHorizontalBoxSlot* ButtonSlot = RowBox->AddChildToHorizontalBox(Buttons[Index]))
			{
				ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
				ButtonSlot->SetVerticalAlignment(VAlign_Fill);
				const float Half = ButtonGap * 0.5f;
				ButtonSlot->SetPadding(FMargin(Index > First ? Half : 0.0f, 0.0f, Index < First + Sizes[Row] - 1 ? Half : 0.0f, 0.0f));
			}
		}
		First += Sizes[Row];
	}
	LabelScale = -1.0f; // new buttons may be among them: set every one
	ApplyLabelScale(Width);
	// A button whose label has not been measured yet is hidden (still laid out, so it gets measured)
	// until the rows are chosen again with its width; every other button stays as it is, under the
	// finger or the mouse included.
	ButtonRows->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	for (int32 Index = 0; Index < Buttons.Num(); ++Index)
	{
		UUserWidget* Button = Buttons[Index];
		if (!Button)
		{
			continue;
		}
		const ESlateVisibility Shown = CastChecked<UUserWidget>(Button->GetClass()->GetDefaultObject())->GetVisibility();
		const ESlateVisibility Wanted = LabelWidths[Index] > 0.0f ? Shown : ESlateVisibility::Hidden;
		if (Button->GetVisibility() != Wanted)
		{
			Button->SetVisibility(Wanted);
		}
	}
}

void URammsInteractionPanelBase::ApplyLabelScale(float Width)
{
	// One scale for every label, the largest at which each fits its button: labels of one panel are
	// the same size, whatever their length.
	float Scale = 1.0f;
	int32 First = 0;
	for (const int32 Size : RowSizes)
	{
		const float Each = (Width - ButtonGap * (Size - 1)) / Size;
		for (int32 Index = First; Index < First + Size; ++Index)
		{
			if (LabelWidths[Index] > 0.0f)
			{
				Scale = FMath::Min(Scale, (Each - ButtonLabelMargin) / LabelWidths[Index]);
			}
		}
		First += Size;
	}
	// No floor beyond keeping it positive: a scale raised above the fitting one would draw the label
	// wider than its button, and the scale box (UserSpecified) no longer shrinks it to fit.
	Scale = FMath::Clamp(Scale, 0.01f, 1.0f);
	if (FMath::IsNearlyEqual(Scale, LabelScale, 0.005f))
	{
		return;
	}
	LabelScale = Scale;
	for (UUserWidget* Button : Buttons)
	{
		if (!Button || !Button->WidgetTree)
		{
			continue;
		}
		// The label's scale box (RAMMS_Button: ScaleBox_0) draws it at this scale instead of fitting
		// it to its own button.
		Button->WidgetTree->ForEachWidget([Scale](UWidget* Widget) {
			if (UScaleBox* Box = Cast<UScaleBox>(Widget))
			{
				Box->SetStretch(EStretch::UserSpecified);
				Box->SetUserSpecifiedScale(Scale);
			}
		});
	}
}

void URammsInteractionPanelBase::SetProgressPercent(float Fraction)
{
	// RAMMS_ProgressBar's SetPercent is a Blueprint function: called by name, with whatever float type
	// its parameter has.
	UFunction* Function = ProgressBar ? ProgressBar->FindFunction(TEXT("SetPercent")) : nullptr;
	if (!Function)
	{
		return;
	}
	uint8* Params = static_cast<uint8*>(FMemory_Alloca_Aligned(Function->ParmsSize, Function->GetMinAlignment()));
	FMemory::Memzero(Params, Function->ParmsSize);
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		It->InitializeValue_InContainer(Params);
	}
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm))
		{
			continue;
		}
		if (FDoubleProperty* AsDouble = CastField<FDoubleProperty>(*It))
		{
			AsDouble->SetPropertyValue_InContainer(Params, Fraction);
		}
		else if (FFloatProperty* AsFloat = CastField<FFloatProperty>(*It))
		{
			AsFloat->SetPropertyValue_InContainer(Params, Fraction);
		}
		break;
	}
	ProgressBar->ProcessEvent(Function, Params);
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		It->DestroyValue_InContainer(Params);
	}
}

bool URammsInteractionPanelBase::IsShowing() const
{
	// A widget whose ancestor is collapsed keeps its last geometry but stops ticking: a tick in the
	// last quarter second means it is being drawn.
	return IsVisible() && GetRenderOpacity() > 0.05f && LastTickSeconds >= 0.0
		&& FPlatformTime::Seconds() - LastTickSeconds < 0.25;
}

void URammsInteractionPanelBase::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	LastTickSeconds = FPlatformTime::Seconds();
	// Once the area has a size (or it changes: the interface size setting, a rotation) the rows are
	// chosen again. Only a different choice moves a button.
	if (Buttons.Num() == 0)
	{
		return;
	}
	// New buttons: their labels have been laid out (hidden) once, so their widths are known now, and
	// the rows can be chosen from them. A label with no width yet (no text) is looked at again next frame.
	const bool bWasMeasured = !LabelWidths.Contains(0.0f);
	bool	   bMeasured = bWasMeasured || MeasureLabels();
	if (!bMeasured && ++MeasureFrames >= 3)
	{
		// An empty label never gets a width: do not hide the buttons for it.
		for (float& LabelWidth : LabelWidths)
		{
			LabelWidth = LabelWidth > 0.0f ? LabelWidth : 1.0f;
		}
		bMeasured = true;
	}
	if (bMeasured && !bWasMeasured)
	{
		LayoutButtons(true);
	}
	else if (FMath::Abs(ButtonAreaWidth() - LaidOutWidth) > 1.0f)
	{
		LayoutButtons(false);
	}
}

#undef LOCTEXT_NAMESPACE
