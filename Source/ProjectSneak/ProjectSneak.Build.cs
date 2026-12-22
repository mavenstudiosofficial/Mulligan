// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ProjectSneak : ModuleRules
{
	public ProjectSneak(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[] 
		{ 
			"VariantManagerContent", 
			"GameplayAbilities", 
			"GameplayTasks", 
			"GameplayTags",
			"NavigationSystem",
			"AdvancedSessions",
			"CoreOnline",
			"Networking",
			"Sockets",
			"AkAudio",
			"Slate",
			"SlateCore"
		});

		if (Target.Configuration != UnrealTargetConfiguration.Shipping && Target.Configuration != UnrealTargetConfiguration.Test)
		{
			PrivateDependencyModuleNames.Add("WwiseSoundEngine");
		}
		
		PublicDependencyModuleNames.AddRange(new string[] 
		{ 
			"Core", 
			"CoreUObject", 
			"Engine", 
			"InputCore", 
			"HeadMountedDisplay", 
			"EnhancedInput",
			"AdvancedSessions",
			"OnlineSubsystem",
			"OnlineSubsystemUtils",
			"UMG"
		});
		
		DynamicallyLoadedModuleNames.Add("OnlineSubsystemSteam");
	}
}

