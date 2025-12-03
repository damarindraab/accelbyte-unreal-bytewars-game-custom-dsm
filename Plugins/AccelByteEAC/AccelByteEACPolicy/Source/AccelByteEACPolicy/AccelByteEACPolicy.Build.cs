// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AccelByteEACPolicy : ModuleRules
{
	public AccelByteEACPolicy(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(new string[] 
		{
			"Public"
		});
		PrivateIncludePaths.AddRange(new string[] 
		{
			"Private"
		});

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Sockets",
				"Json",
				"JsonUtilities",
				"HTTP",
				"WebSockets",
				"Networking",
				"SSL",
				"Icmp",
				"AccelByteUe4Sdk",
				"EOSSDK",
				"EOSShared",
				"OnlineSubsystemEOS",
				"OnlineSubsystemAccelByte"
			}
		);

		PrivateDependencyModuleNames.AddRange(new string[]
			{
				"OpenSSL",
				"Projects",
				"OnlineSubsystem",
				"OnlineSubsystemUtils",
				"AccelByteUe4SdkCustomization"
				// ... add private dependencies that you statically link with here ...	
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"Settings"
			});
		}
		PublicDefinitions.Add("AB_EAC_PACKAGE=1");
	}
}
