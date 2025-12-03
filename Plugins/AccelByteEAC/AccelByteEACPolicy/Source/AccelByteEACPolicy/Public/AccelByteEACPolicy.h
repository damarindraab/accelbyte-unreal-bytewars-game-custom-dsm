// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAccelByteEACPolicy, Log, All);

#define ACCELBYTE_EAC_POLICY_LOG(Verbosity, Format, ...) \
	UE_LOG(LogAccelByteEACPolicy, Verbosity, TEXT("%s: ") Format, ANSI_TO_TCHAR(__FUNCTION__), ##__VA_ARGS__)

class FAccelByteEACPolicyModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
