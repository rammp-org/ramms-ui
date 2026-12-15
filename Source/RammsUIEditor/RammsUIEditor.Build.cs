// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

/** Editor tools for RammsUI: the theme editor (Tools > RAMMS Theme Editor). */
public class RammsUIEditor : ModuleRules
{
	public RammsUIEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"UMG",
				"UnrealEd",		 // GEditor, FEditorDelegates
				"PropertyEditor", // the theme's details view
				"PropertyPath",	 // pointing a details row out
				"ToolMenus",	 // Tools menu entry, Content Browser asset menu
				"ContentBrowser",
				"Projects",		 // the plugin's folder, for the source index and the sample robot
				"Json",
				"JsonUtilities", // the preview robot, saved as JSON
				"RammsUI",
				"RammsControl",
			});
	}
}
