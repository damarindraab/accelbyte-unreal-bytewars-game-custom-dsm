// Copyright (c) 2023 AccelByte Inc. All Rights Reserved.
// This is licensed software from AccelByte Inc, for limitations
// and restrictions contact your company contract manager.

#pragma once

#include "CoreMinimal.h"
#include "MultiplayerDSEssentialsSubsystemBase.h"
#include "OnlineSessionInterfaceV2AccelByte.h"
#include "Models/AccelByteDSHubModels.h"
#include "MultiplayerDSEssentialsSubsystemCustom.generated.h"

namespace AccelByte
{
class FServerApiClient;
}

UCLASS()
class ACCELBYTEWARS_API UMultiplayerDSEssentialsSubsystemCustom : public UMultiplayerDSEssentialsSubsystemBase
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

protected:
	virtual FString GetServerSubsystemMode() const override { return TEXT("Custom"); }
	virtual bool IsAMSServer() const override { return false; }

private:
	void RegisterServer(FName SessionName);
	void OnRegisterServerComplete(bool bSucceeded);

	void UnregisterServer(FName SessionName);
	void OnUnregisterServerComplete(bool bSucceeded);

#pragma region "AMS Operations"
	void SendServerReady(FName SessionName);
	void OnSendServerReadyComplete(bool bSucceeded);

	void OnAMSConnected();
	void OnAMSConnectionError(const FString& ErrorMessage);
	void OnAMSConnectionClosed(int32 StatusCode, const FString& Reason, bool bWasClean);
	void StartWatchdogPing();
	void StopWatchdogPing();
	void TickWatchdogPing();
	void OnAMSDrainReceived();
	void ExecuteDrainLogic();
#pragma endregion

#pragma region "DSHub Operations"
	void ConnectToDSHub();
	void DisconnectFromDSHub() const;
	void OnDSHubConnectionError(const FString& ErrorMessage);
	void OnDSHubConnectionClosed(int32 StatusCode, const FString& Reason, bool bWasClean);
	void OnV2SessionEnded(const FName SessionName);
	void OnV2SessionEndedNotification(const FAccelByteModelsSessionEndedNotification& Notification);
	void OnServerClaimedNotification(const FAccelByteModelsServerClaimedNotification& Notification);
	void BootstrapClaimedSessionIntoOSS(const FString& ClaimedSessionId) const;
	void OnGetClaimedSessionSuccess(const FAccelByteModelsV2GameSession& SessionInfo);
	void OnGetClaimedSessionError(int32 ErrorCode, const FString& ErrorMessage);
	void OnSetSessionReadyComplete();
#pragma endregion

	TSharedPtr<FAccelByteModelsV2GameSession> GetSessionInfo(FName SessionName) const;
	TSharedPtr<AccelByte::FServerApiClient, ESPMode::ThreadSafe> GetServerApiClient() const;

	FOnlineSessionV2AccelBytePtr ABSessionInt;
	bool bPendingRegisterServerComplete = false;
	bool bWaitingForAMSReady = false;
	bool bServerAlreadyRegister = false;
	bool bUnregisterServerRunning = false;
	FString PendingClaimedSessionId;
	TSharedPtr<FAccelByteModelsV2GameSession> ClaimedSessionCache;
	FTimerHandle DrainLogicTimerHandle;
	FTimerHandle WatchdogPingTimerHandle;
};
