// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class URammsUIStyle;

/** A place in the source that reads a theme value. */
struct FRammsThemeUse
{
	FString File; // absolute
	FString ShortFile;
	int32	Line = 0;
	FString Function; // the enclosing Class::Function, where the file says
	FString Code;
	/** The whole group is handed on there (ApplySliderStyle(Slider, Style->Slider)), not this value by name. */
	bool bWholeGroup = false;
};

/**
 * One value of a theme: a member of one of URammsUIStyle's groups (Colors.Primary, Typography.Body,
 * Slider.ThumbSize). Found by reflection, so a new member is a new token with nothing to register.
 */
struct FRammsThemeToken
{
	FString							   Group; // the URammsUIStyle property: Colors, Typography, Slider, ...
	FString							   Name;  // the member: Primary, Body, ThumbSize, ...
	FProperty*						   GroupProperty = nullptr;
	FProperty*						   Property = nullptr;
	TArray<TSharedPtr<FRammsThemeUse>> Uses;

	FString Path() const { return Group + TEXT(".") + Name; }

	void*		Value(URammsUIStyle* Style) const;
	const void* Value(const URammsUIStyle* Style) const { return Value(const_cast<URammsUIStyle*>(Style)); }

	/** The value, short: a colour as its sRGB hex, a font as its size and face, a number as it is. */
	FString Describe(const URammsUIStyle* Style) const;

	/** The colour, for a colour value. */
	TOptional<FLinearColor> Colour(const URammsUIStyle* Style) const;

	/** Make this value impossible to miss in Style (a copy): a colour magenta, a font larger with a magenta
	 *  outline, a size or a margin much larger, a switch flipped. False where there is nothing to show. */
	bool MakeLoud(URammsUIStyle* Style) const;
};

namespace RammsThemeTokens
{
	/** Every value of URammsUIStyle, in its groups' order. */
	TArray<TSharedPtr<FRammsThemeToken>> Gather();

	/** Fill each token's Uses from the C++ in Dirs (by name: Group.Name, a group's getters, the whole group
	 *  handed on). The theme's own factories (CreateSimTheme, ApplySimLook, ...) set values rather than use
	 *  them, and are left out. */
	void IndexUses(TArray<TSharedPtr<FRammsThemeToken>>& Tokens, const TArray<FString>& Dirs);

	/** Gather + IndexUses over SourceDirs, done once per editor session (reading the source takes a moment);
	 *  bAgain does it again. */
	TArray<TSharedPtr<FRammsThemeToken>> Indexed(bool bAgain);

	/** The source folders to index: this project's and its plugins'. */
	TArray<FString> SourceDirs();

	/** WCAG contrast ratio of two colours (linear, alpha ignored). */
	float Contrast(const FLinearColor& A, const FLinearColor& B);
} // namespace RammsThemeTokens
