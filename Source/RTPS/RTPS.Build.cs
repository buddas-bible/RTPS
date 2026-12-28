// Fill out your copyright notice in the Description page of Project Settings.

using UnrealBuildTool;

public class RTPS : ModuleRules
{
	public RTPS(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[] { 
			"Core", "CoreUObject", "Engine", "InputCore", "UMG",
			"GameplayAbilities", "GameplayTags", "GameplayTasks", "ProceduralMeshComponent",
			"EnhancedInput", "OnlineSubsystem", "OnlineSubsystemSteam", "OnlineSubsystemNull", "OnlineSubsystemUtils",
        });

		// Uncomment if you are using Slate UI
		PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore", "Json", "Niagara", "PCG", "Landscape", "RenderCore", "RHI", "LevelSequence", "MovieScene" });

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd" });
		}
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
