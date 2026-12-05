// Copyright 1998-2019 Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class RammsUI : ModuleRules
{
	public RammsUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicIncludePaths.AddRange(
			new string[] { 
				// ... add public include paths required here ...
			}
			);


		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);


		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"RHI", "RenderCore", // Needed to use the RenderRequest / RHI framework
				"Projects",
				"UMG", // For UUserWidget and UMG components
				"Slate", "SlateCore", // For Slate/UMG styling (FSlateFontInfo, etc.)
				"RammsStreaming", // Public: RammsStreamProtocol.h exposed via RammsStreamCameraBridge.h
				"RammsControl", // control-surface model the panels render / drive
				"CameraCapture", // URammsCameraCapturePanel drives the capture subsystem
				"DeveloperSettings", // URammsControlHUDSettings
				"ProceduralMeshComponent",
				"GeometryFramework", // UDynamicMeshComponent / UDynamicMesh (URammsPOICubeComponent)
				"GeometryCore",      // FDynamicMesh3
                "Json"
				// ... add other public dependencies that you statically link with here ...
			}
			);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Json",          // FJsonObject/FJsonSerializer used by StreamCameraBridge
				"JsonUtilities", // FJsonObjectConverter used by RammsJsonLibrary
				"Sockets",       // URammsSettingsPanel shows the device's IP addresses
				"EngineSettings", // UGeneralProjectSettings: the version URammsSettingsPanel shows
				"HTTPServer",     // FHttpServerRequest: RammsConnectionStatus counts Remote Control's requests
				"HTTP",           // RammsConnectionStatus asks the UI streamer (rammpui-stream.sh) for its viewers
				"RemoteControl"   // ARammsBridgeReceiver keeps the presets that bind it loaded (no platform allow list, unlike WebRemoteControl)
			}
			);

		// RammsConnectionStatus reads Remote Control's servers through IWebRemoteControlModule, a module
		// interface found at run time (FModuleManager::GetModulePtr): its header only, nothing linked.
		PrivateIncludePathModuleNames.Add("WebRemoteControl");

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			// RammsTouchLinux: SDL calls for touchscreens and the touch cancels UE's Linux layer drops (linked as Slate links it).
			AddEngineThirdPartyPrivateStaticDependencies(Target, "SDL3");
		}

		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
