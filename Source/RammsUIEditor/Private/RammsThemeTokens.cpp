// Copyright Epic Games, Inc. All Rights Reserved.

#include "RammsThemeTokens.h"
#include "UI/RammsUIStyle.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Styling/SlateBrush.h"

namespace
{
	const FLinearColor Loud(1.0f, 0.0f, 1.0f, 1.0f); // magenta: no theme uses it

	bool IsStruct(const FProperty* Property, const UScriptStruct* Struct)
	{
		const FStructProperty* S = CastField<FStructProperty>(Property);
		return S && S->Struct == Struct;
	}

	/** Groups whose members are not values but a value's parts: shown as one token. */
	bool IsValueStruct(const UScriptStruct* Struct)
	{
		return Struct == TBaseStructure<FLinearColor>::Get() || Struct == FSlateFontInfo::StaticStruct()
			|| Struct == TBaseStructure<FMargin>::Get() || Struct == TBaseStructure<FVector2D>::Get()
			|| Struct == FSlateBrush::StaticStruct();
	}

	/** The theme's own code: where values are set, not used. */
	bool IsThemeFactory(const FString& Function)
	{
		static const TCHAR* Factories[] = { TEXT("URammsUIStyle::Create"), TEXT("URammsUIStyle::Reset"), TEXT("URammsUIStyle::ApplySimLook"),
			TEXT("URammsUIStyle::CopyFrom"), TEXT("URammsUIStyle::Make"), TEXT("URammsUIStyle::DuplicateAsAsset") };
		for (const TCHAR* Prefix : Factories)
		{
			if (Function.StartsWith(Prefix))
			{
				return true;
			}
		}
		return false;
	}
} // namespace

void* FRammsThemeToken::Value(URammsUIStyle* Style) const
{
	if (!Style || !GroupProperty || !Property)
	{
		return nullptr;
	}
	void* GroupValue = GroupProperty->ContainerPtrToValuePtr<void>(Style);
	return Property == GroupProperty ? GroupValue : Property->ContainerPtrToValuePtr<void>(GroupValue);
}

TOptional<FLinearColor> FRammsThemeToken::Colour(const URammsUIStyle* Style) const
{
	if (IsStruct(Property, TBaseStructure<FLinearColor>::Get()))
	{
		if (const FLinearColor* C = static_cast<const FLinearColor*>(Value(Style)))
		{
			return *C;
		}
	}
	return {};
}

FString FRammsThemeToken::Describe(const URammsUIStyle* Style) const
{
	const void* V = Value(Style);
	if (!V)
	{
		return FString();
	}
	if (TOptional<FLinearColor> C = Colour(Style))
	{
		const FColor S = C->ToFColorSRGB();
		return C->A < 0.999f ? FString::Printf(TEXT("#%02X%02X%02X @%.2f"), S.R, S.G, S.B, C->A) : FString::Printf(TEXT("#%02X%02X%02X"), S.R, S.G, S.B);
	}
	if (IsStruct(Property, FSlateFontInfo::StaticStruct()))
	{
		const FSlateFontInfo* F = static_cast<const FSlateFontInfo*>(V);
		if (F->Size <= 0.0f)
		{
			return TEXT("unset");
		}
		const FString Face = F->TypefaceFontName.IsNone() ? FString() : TEXT(" ") + F->TypefaceFontName.ToString();
		return FString::Printf(TEXT("%g pt%s"), F->Size, *Face);
	}
	if (const FFloatProperty* P = CastField<FFloatProperty>(Property))
	{
		return FString::Printf(TEXT("%g"), P->GetPropertyValue(V));
	}
	if (IsStruct(Property, FSlateBrush::StaticStruct()))
	{
		const FSlateBrush* B = static_cast<const FSlateBrush*>(V);
		return B->GetResourceObject() ? B->GetResourceObject()->GetName() : TEXT("none");
	}
	FString Text;
	Property->ExportTextItem_Direct(Text, V, nullptr, nullptr, PPF_None);
	return Text;
}

bool FRammsThemeToken::MakeLoud(URammsUIStyle* Style) const
{
	void* V = Value(Style);
	if (!V)
	{
		return false;
	}
	if (IsStruct(Property, TBaseStructure<FLinearColor>::Get()))
	{
		*static_cast<FLinearColor*>(V) = Loud;
		return true;
	}
	if (IsStruct(Property, FSlateFontInfo::StaticStruct()))
	{
		FSlateFontInfo* F = static_cast<FSlateFontInfo*>(V);
		if (F->Size <= 0.0f)
		{
			return false; // unset: the widgets fall back to another font
		}
		F->Size = FMath::RoundToFloat(F->Size * 1.5f + 2.0f);
		F->OutlineSettings.OutlineSize = 2;
		F->OutlineSettings.OutlineColor = Loud;
		return true;
	}
	if (IsStruct(Property, TBaseStructure<FMargin>::Get()))
	{
		FMargin* M = static_cast<FMargin*>(V);
		*M = FMargin(M->Left + 12.0f, M->Top + 12.0f, M->Right + 12.0f, M->Bottom + 12.0f);
		return true;
	}
	if (IsStruct(Property, TBaseStructure<FVector2D>::Get()))
	{
		FVector2D* P = static_cast<FVector2D*>(V);
		*P = *P * 1.6 + FVector2D(8.0, 8.0);
		return true;
	}
	if (IsStruct(Property, FSlateBrush::StaticStruct()))
	{
		static_cast<FSlateBrush*>(V)->TintColor = FSlateColor(Loud);
		return true;
	}
	if (const FFloatProperty* P = CastField<FFloatProperty>(Property))
	{
		const float Was = P->GetPropertyValue(V);
		// An amount (an opacity, a mix) flips to the other end; a size grows well past itself.
		const bool bAmount = P->HasMetaData(TEXT("ClampMax")) && P->GetFloatMetaData(TEXT("ClampMax")) <= 1.0f;
		P->SetPropertyValue(V, bAmount ? (Was < 0.5f ? 1.0f : 0.0f) : Was * 2.5f + 6.0f);
		return true;
	}
	if (const FIntProperty* P = CastField<FIntProperty>(Property))
	{
		P->SetPropertyValue(V, P->GetPropertyValue(V) * 2 + 4);
		return true;
	}
	if (const FDoubleProperty* P = CastField<FDoubleProperty>(Property))
	{
		P->SetPropertyValue(V, P->GetPropertyValue(V) * 2.5 + 6.0);
		return true;
	}
	if (const FBoolProperty* P = CastField<FBoolProperty>(Property))
	{
		P->SetPropertyValue(V, !P->GetPropertyValue(V));
		return true;
	}
	return false;
}

TArray<TSharedPtr<FRammsThemeToken>> RammsThemeTokens::Gather()
{
	TArray<TSharedPtr<FRammsThemeToken>> Out;
	for (TFieldIterator<FProperty> It(URammsUIStyle::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		FStructProperty* Group = CastField<FStructProperty>(*It);
		if (!Group || !Group->HasAnyPropertyFlags(CPF_Edit))
		{
			continue; // StyleName, HudLook: what the theme is, not how it draws
		}
		const auto Add = [&Out, Group](FProperty* Member) {
			TSharedPtr<FRammsThemeToken> Token = MakeShared<FRammsThemeToken>();
			Token->Group = Group->GetName();
			Token->Name = Member == Group ? FString() : Member->GetName();
			Token->GroupProperty = Group;
			Token->Property = Member;
			Out.Add(Token);
		};
		if (IsValueStruct(Group->Struct))
		{
			Add(Group);
			continue;
		}
		for (TFieldIterator<FProperty> M(Group->Struct); M; ++M)
		{
			if (M->HasAnyPropertyFlags(CPF_Edit))
			{
				Add(*M);
			}
		}
	}
	return Out;
}

TArray<TSharedPtr<FRammsThemeToken>> RammsThemeTokens::Indexed(bool bAgain)
{
	static TArray<TSharedPtr<FRammsThemeToken>> Cache;
	if (bAgain || Cache.Num() == 0)
	{
		Cache = Gather();
		IndexUses(Cache, SourceDirs());
	}
	return Cache;
}

TArray<FString> RammsThemeTokens::SourceDirs()
{
	TArray<FString> Dirs;
	const FString	Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	Dirs.Add(Project / TEXT("Source"));
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		const FString Base = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
		if (Base.StartsWith(Project))
		{
			Dirs.Add(Base / TEXT("Source"));
		}
	}
	return Dirs;
}

void RammsThemeTokens::IndexUses(TArray<TSharedPtr<FRammsThemeToken>>& Tokens, const TArray<FString>& Dirs)
{
	TMap<FString, TArray<TSharedPtr<FRammsThemeToken>>> ByGroup;
	TMap<FString, TSharedPtr<FRammsThemeToken>>			ByPath;
	for (const TSharedPtr<FRammsThemeToken>& Token : Tokens)
	{
		Token->Uses.Reset();
		ByGroup.FindOrAdd(Token->Group).Add(Token);
		ByPath.Add(Token->Path(), Token);
	}
	FString GroupAlternatives;
	for (const auto& Pair : ByGroup)
	{
		GroupAlternatives += (GroupAlternatives.IsEmpty() ? TEXT("") : TEXT("|")) + Pair.Key;
	}
	// Group.Member (a member, or a getter on the group: Slider.GetThumbHoveredColor()).
	const FRegexPattern Member(FString::Printf(TEXT("\\b(%s)\\s*\\.\\s*([A-Za-z_]\\w*)"), *GroupAlternatives));
	// The whole group handed on: ApplySliderStyle(Slider, Style->Slider).
	const FRegexPattern Whole(FString::Printf(TEXT("(?:->|\\.)\\s*(%s)\\s*[),;]"), *GroupAlternatives));
	// A function's definition: a line that starts at column 0 and names Class::Function(.
	const FRegexPattern Definition(TEXT("^[A-Za-z_][^;=]*?\\b(\\w+::~?\\w+)\\s*\\("));
	// Getters on a group, by the member they read where the name alone does not say.
	const TMap<FString, TArray<FString>> Getters = {
		{ TEXT("Interaction.GetActionButtonFont"), { TEXT("ActionButtonLabelFont") } },
		{ TEXT("Interaction.GetDisplayModeIcon"), { TEXT("FullscreenModeIcon"), TEXT("WindowedModeIcon"), TEXT("CornerModeIcon"), TEXT("WidgetModeIcon") } },
	};

	TArray<FString> Files;
	for (const FString& Dir : Dirs)
	{
		IFileManager::Get().FindFilesRecursive(Files, *Dir, TEXT("*.cpp"), true, false, false);
		IFileManager::Get().FindFilesRecursive(Files, *Dir, TEXT("*.h"), true, false, false);
	}
	const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	for (const FString& File : Files)
	{
		if (File.Contains(TEXT("/RammsUIEditor/")))
		{
			continue; // these tools: they name the values in their help, they do not draw with them
		}
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *File) || !Text.Contains(TEXT("Style")))
		{
			continue;
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, false);
		FString Short = File;
		FPaths::MakePathRelativeTo(Short, *Project);
		FString Function;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			FString Line = Lines[I];
			if (Line.StartsWith(TEXT("}")))
			{
				Function.Reset(); // a function's end at column 0: what follows is not in it
			}
			if (Line.Len() > 0 && !FChar::IsWhitespace(Line[0]) && Line[0] != '/' && Line[0] != '#')
			{
				FRegexMatcher Def(Definition, Line);
				if (Def.FindNext())
				{
					Function = Def.GetCaptureGroup(1);
				}
			}
			if (const int32 Comment = Line.Find(TEXT("//")); Comment != INDEX_NONE)
			{
				Line.LeftInline(Comment); // a trailing comment names values, it does not read them
			}
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.StartsWith(TEXT("//")) || Trimmed.StartsWith(TEXT("*")) || Trimmed.StartsWith(TEXT("/*")) || IsThemeFactory(Function))
			{
				continue;
			}
			const auto Use = [&](bool bWhole) {
				TSharedPtr<FRammsThemeUse> U = MakeShared<FRammsThemeUse>();
				U->File = File;
				U->ShortFile = Short;
				U->Line = I + 1;
				U->Function = Function;
				U->Code = Trimmed.Left(200);
				U->bWholeGroup = bWhole;
				return U;
			};
			FRegexMatcher M(Member, Line);
			while (M.FindNext())
			{
				const FString	Group = M.GetCaptureGroup(1);
				FString			Name = M.GetCaptureGroup(2);
				TArray<FString> Names;
				if (const TArray<FString>* Mapped = Getters.Find(Group + TEXT(".") + Name))
				{
					Names = *Mapped;
				}
				else
				{
					Name.RemoveFromStart(TEXT("Get"));
					Name.RemoveFromStart(TEXT("Effective"));
					Names.Add(Name);
				}
				for (const FString& N : Names)
				{
					if (TSharedPtr<FRammsThemeToken>* Token = ByPath.Find(Group + TEXT(".") + N))
					{
						(*Token)->Uses.Add(Use(false));
					}
				}
			}
			FRegexMatcher W(Whole, Line);
			while (W.FindNext())
			{
				if (const TArray<TSharedPtr<FRammsThemeToken>>* Members = ByGroup.Find(W.GetCaptureGroup(1)))
				{
					const TSharedPtr<FRammsThemeUse> U = Use(true);
					for (const TSharedPtr<FRammsThemeToken>& Token : *Members)
					{
						Token->Uses.Add(U);
					}
				}
			}
		}
	}
}

float RammsThemeTokens::Contrast(const FLinearColor& A, const FLinearColor& B)
{
	const auto	L = [](const FLinearColor& C) { return 0.2126f * C.R + 0.7152f * C.G + 0.0722f * C.B; };
	const float LA = L(A), LB = L(B);
	return (FMath::Max(LA, LB) + 0.05f) / (FMath::Min(LA, LB) + 0.05f);
}
