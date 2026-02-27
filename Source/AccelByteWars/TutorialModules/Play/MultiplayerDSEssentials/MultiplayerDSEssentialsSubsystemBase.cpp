// Copyright (c) 2023 AccelByte Inc. All Rights Reserved.
// This is licensed software from AccelByte Inc, for limitations
// and restrictions contact your company contract manager.


#include "MultiplayerDSEssentialsSubsystemBase.h"

bool UMultiplayerDSEssentialsSubsystemBase::ShouldCreateSubsystem(UObject* Outer) const
{
	const bool bSuperShouldCreate = Super::ShouldCreateSubsystem(Outer);

	constexpr const TCHAR* ConfigSection = TEXT("/ByteWars/TutorialModule.DSEssentials");
	constexpr const TCHAR* ConfigKeyMode = TEXT("ServerSubsystemMode");
	const FString CurrentMode = GetServerSubsystemMode();

	FString RequestedMode;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ServerSubsystemMode="), RequestedMode)
		|| GConfig->GetString(ConfigSection, ConfigKeyMode, RequestedMode, GEngineIni))
	{
		// Explicit mode selection should be able to force this DS subsystem even if
		// TutorialModule asset active-state is currently disabled.
		return !CurrentMode.IsEmpty() && RequestedMode.Equals(CurrentMode, ESearchCase::IgnoreCase);
	}

	if (!bSuperShouldCreate)
	{
		return false;
	}

	bool bUseAMS = true;
	FString UseAMSString;
	if (FParse::Value(FCommandLine::Get(), TEXT("-bServerUseAMS="), UseAMSString))
	{
		bUseAMS = !UseAMSString.Equals(TEXT("false"), ESearchCase::IgnoreCase);
	}
	else
	{
		GConfig->GetBool(ConfigSection, TEXT("bServerUseAMS"), bUseAMS, GEngineIni);
	}

	return IsAMSServer() == bUseAMS;
}
