// Copyright (c) 2023 AccelByte Inc. All Rights Reserved.
// This is licensed software from AccelByte Inc, for limitations
// and restrictions contact your company contract manager.

#include "MultiplayerDSEssentialsSubsystemCustom.h"

#include "Core/AccelByteInstance.h"
#include "Core/AccelByteServerApiClient.h"
#include "Core/GameModes/AccelByteWarsGameMode.h"
#include "Core/System/AccelByteWarsGameSession.h"
#include "GameServerApi/AccelByteServerAMSApi.h"
#include "GameServerApi/AccelByteServerDSHubApi.h"
#include "GameServerApi/AccelByteServerSessionApi.h"
#include "MultiplayerDSEssentialsLog.h"
#include "MultiplayerDSEssentialsModels.h"
#include "OnlineSubsystemAccelByte.h"
#include "OnlineSubsystemUtils.h"

void UMultiplayerDSEssentialsSubsystemCustom::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	AAccelByteWarsGameSession::OnRegisterServerDelegates.AddUObject(this, &ThisClass::RegisterServer);
	AAccelByteWarsGameSession::OnUnregisterServerDelegates.AddUObject(this, &ThisClass::UnregisterServer);

	ABSessionInt = StaticCastSharedPtr<FOnlineSessionV2AccelByte>(Online::GetSessionInterface(GetWorld()));
	ensure(ABSessionInt);
}

void UMultiplayerDSEssentialsSubsystemCustom::Deinitialize()
{
	Super::Deinitialize();

	AAccelByteWarsGameSession::OnRegisterServerDelegates.RemoveAll(this);
	AAccelByteWarsGameSession::OnUnregisterServerDelegates.RemoveAll(this);
	PendingClaimedSessionId.Empty();
	ClaimedSessionCache.Reset();
	StopWatchdogPing();

	if (const auto ServerApiClient = GetServerApiClient(); ServerApiClient.IsValid())
	{
		ServerApiClient->ServerAMS.SetOnConnectSuccess(AccelByte::GameServerApi::ServerAMS::FConnectSuccess());
		ServerApiClient->ServerAMS.SetOnConnectError(AccelByte::GameServerApi::ServerAMS::FConnectError());
		ServerApiClient->ServerAMS.SetOnConnectionClosed(AccelByte::GameServerApi::ServerAMS::FConnectionClosed());
		ServerApiClient->ServerAMS.SetOnAMSDrainReceivedDelegate(AccelByte::GameServerApi::ServerAMS::FOnAMSDrainReceived());
		DisconnectFromDSHub();
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::RegisterServer(const FName SessionName)
{
	UE_LOG_MultiplayerDSEssentials(Verbose, TEXT("called"))

	if (!ABSessionInt)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Session interface is null"))
		OnRegisterServerComplete(false);
		return;
	}
	if (!IsRunningDedicatedServer())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("The game instance is not a dedicated server"));
		OnRegisterServerComplete(false);
		return;
	}
	if (bServerAlreadyRegister)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("The server is already registered"));
		OnRegisterServerComplete(false);
		return;
	}

	bPendingRegisterServerComplete = true;
	SendServerReady(SessionName);
}

void UMultiplayerDSEssentialsSubsystemCustom::OnRegisterServerComplete(const bool bSucceeded)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("succeeded: %s"), *FString(bSucceeded ? TEXT("TRUE") : TEXT("FALSE")))

	if (bSucceeded)
	{
		bServerAlreadyRegister = true;
	}

	AAccelByteWarsGameMode::OnRegisterServerCompleteDelegates.Broadcast(bSucceeded);
}

void UMultiplayerDSEssentialsSubsystemCustom::UnregisterServer(const FName SessionName)
{
	UE_LOG_MultiplayerDSEssentials(Verbose, TEXT("called"))

	if (!ABSessionInt)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Session interface is null"))
		OnUnregisterServerComplete(false);
		return;
	}
	if (!IsRunningDedicatedServer())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("The game instance is not a dedicated server"));
		OnUnregisterServerComplete(false);
		return;
	}

	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server API client is null"))
		OnUnregisterServerComplete(false);
		return;
	}

	bPendingRegisterServerComplete = false;
	bWaitingForAMSReady = false;
	bUnregisterServerRunning = true;
	PendingClaimedSessionId.Empty();
	ClaimedSessionCache.Reset();
	StopWatchdogPing();

	ServerApiClient->ServerAMS.SetOnConnectSuccess(AccelByte::GameServerApi::ServerAMS::FConnectSuccess());
	ServerApiClient->ServerAMS.SetOnConnectError(AccelByte::GameServerApi::ServerAMS::FConnectError());
	ServerApiClient->ServerAMS.SetOnConnectionClosed(AccelByte::GameServerApi::ServerAMS::FConnectionClosed());
	ServerApiClient->ServerAMS.SetOnAMSDrainReceivedDelegate(AccelByte::GameServerApi::ServerAMS::FOnAMSDrainReceived());
	if (ServerApiClient->ServerAMS.IsConnected())
	{
		ServerApiClient->ServerAMS.Disconnect();
	}

	DisconnectFromDSHub();

	OnUnregisterServerComplete(true);
}

void UMultiplayerDSEssentialsSubsystemCustom::OnUnregisterServerComplete(const bool bSucceeded)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("succeeded: %s"), *FString(bSucceeded ? TEXT("TRUE") : TEXT("FALSE")))

	bUnregisterServerRunning = false;
	FPlatformMisc::RequestExit(false);
}

#pragma region "AMS Operations"
void UMultiplayerDSEssentialsSubsystemCustom::SendServerReady(const FName SessionName)
{
	UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Send Server Ready (Custom DSProvider example)"));

	if (!ABSessionInt)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Session interface is null"));
		OnSendServerReadyComplete(false);
		return;
	}
	if (!IsRunningDedicatedServer())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("The game instance is not a dedicated server"));
		OnSendServerReadyComplete(false);
		return;
	}
	if (bServerAlreadyRegister)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("The server is already registered and is in the ready state"));
		OnSendServerReadyComplete(false);
		return;
	}

	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server API client is null"));
		OnSendServerReadyComplete(false);
		return;
	}
	if (!ServerApiClient->ServerSettings.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server settings is null"));
		OnSendServerReadyComplete(false);
		return;
	}

	const bool bLoadedAMSSettings = ServerApiClient->ServerSettings->LoadAMSSettings();
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("AMS settings load status: %s, DSId: %s, WatchdogUrl: %s"),
		bLoadedAMSSettings ? TEXT("TRUE") : TEXT("FALSE"),
		*ServerApiClient->ServerSettings->DSId,
		*ServerApiClient->ServerSettings->AMSServerWatchdogUrl);

	if (ServerApiClient->ServerSettings->DSId.IsEmpty())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("DSId is empty. Cannot send AMS ready message."));
		OnSendServerReadyComplete(false);
		return;
	}

	bWaitingForAMSReady = true;
	StartWatchdogPing();

	ServerApiClient->ServerAMS.SetOnAMSDrainReceivedDelegate(
		AccelByte::GameServerApi::ServerAMS::FOnAMSDrainReceived::CreateUObject(this, &ThisClass::OnAMSDrainReceived));
	ServerApiClient->ServerAMS.SetOnConnectSuccess(
		AccelByte::GameServerApi::ServerAMS::FConnectSuccess::CreateUObject(this, &ThisClass::OnAMSConnected));
	ServerApiClient->ServerAMS.SetOnConnectError(
		AccelByte::GameServerApi::ServerAMS::FConnectError::CreateUObject(this, &ThisClass::OnAMSConnectionError));
	ServerApiClient->ServerAMS.SetOnConnectionClosed(
		AccelByte::GameServerApi::ServerAMS::FConnectionClosed::CreateUObject(this, &ThisClass::OnAMSConnectionClosed));

	if (ServerApiClient->ServerAMS.IsConnected())
	{
		OnAMSConnected();
		return;
	}

	ServerApiClient->ServerAMS.Connect();
}

void UMultiplayerDSEssentialsSubsystemCustom::OnSendServerReadyComplete(const bool bSucceeded)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("succeeded: %s"), *FString(bSucceeded ? TEXT("TRUE") : TEXT("FALSE")))

	if (bSucceeded)
	{
		bServerAlreadyRegister = true;
	}

	if (bPendingRegisterServerComplete)
	{
		bPendingRegisterServerComplete = false;
		OnRegisterServerComplete(bSucceeded);
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnAMSConnected()
{
	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		bWaitingForAMSReady = false;
		OnSendServerReadyComplete(false);
		return;
	}
	if (!ServerApiClient->ServerSettings.IsValid())
	{
		bWaitingForAMSReady = false;
		OnSendServerReadyComplete(false);
		return;
	}

	ServerApiClient->ServerAMS.SetOnConnectSuccess(AccelByte::GameServerApi::ServerAMS::FConnectSuccess());
	ServerApiClient->ServerAMS.SetOnConnectError(AccelByte::GameServerApi::ServerAMS::FConnectError());
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Sending AMS ready message for DSId: %s"), *ServerApiClient->ServerSettings->DSId);
	ServerApiClient->ServerAMS.SendReadyMessage();
	ConnectToDSHub();

	bWaitingForAMSReady = false;
	OnSendServerReadyComplete(true);
}

void UMultiplayerDSEssentialsSubsystemCustom::OnAMSConnectionError(const FString& ErrorMessage)
{
	UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Failed to connect to DS provider watchdog websocket (AMS example). Message: %s"), *ErrorMessage)

	if (bWaitingForAMSReady)
	{
		bWaitingForAMSReady = false;
		OnSendServerReadyComplete(false);
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::StartWatchdogPing()
{
	if (!GetWorld())
	{
		return;
	}

	if (GetWorld()->GetTimerManager().IsTimerActive(WatchdogPingTimerHandle))
	{
		return;
	}

	constexpr float WatchdogPingInterval = 10.0f;
	GetWorld()->GetTimerManager().SetTimer(
		WatchdogPingTimerHandle,
		FTimerDelegate::CreateUObject(this, &ThisClass::TickWatchdogPing),
		WatchdogPingInterval,
		true,
		WatchdogPingInterval);
}

void UMultiplayerDSEssentialsSubsystemCustom::StopWatchdogPing()
{
	if (!GetWorld())
	{
		return;
	}

	GetWorld()->GetTimerManager().ClearTimer(WatchdogPingTimerHandle);
}

void UMultiplayerDSEssentialsSubsystemCustom::TickWatchdogPing()
{
	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		return;
	}

	if (!ServerApiClient->ServerAMS.IsConnected())
	{
		ServerApiClient->ServerAMS.Connect();
		return;
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnAMSConnectionClosed(int32 StatusCode, const FString& Reason, bool bWasClean)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("DS provider watchdog disconnected (AMS example). StatusCode: %d, Reason: %s, WasClean: %s"),
		StatusCode, *Reason, bWasClean ? TEXT("TRUE") : TEXT("FALSE"))

	if (bWaitingForAMSReady)
	{
		bWaitingForAMSReady = false;
		OnSendServerReadyComplete(false);
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnAMSDrainReceived()
{
	float DrainDelay = AccelByteWarsUtility::GetLaunchParamFloatValueOrDefault(
		KEY_DRAIN_LOGIC_DELAY,
		SECTION_DRAIN_LOGIC_DELAY,
		DEFAULT_DRAIN_LOGIC_DELAY);

	GetWorld()->GetTimerManager().SetTimer(
		DrainLogicTimerHandle,
		FTimerDelegate::CreateUObject(this, &ThisClass::ExecuteDrainLogic),
		DrainDelay,
		false,
		DrainDelay);

	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Received DS provider drain message (AMS example). Wait %f seconds before executing drain logic."), DrainDelay);
}

void UMultiplayerDSEssentialsSubsystemCustom::ExecuteDrainLogic()
{
	const TSharedPtr<FAccelByteModelsV2GameSession> SessionInfo = GetSessionInfo(NAME_GameSession);
	if (SessionInfo && SessionInfo->IsActive)
	{
		UE_LOG_MultiplayerDSEssentials(Log, TEXT("Received DS provider drain message (AMS example) while session still active; Ignoring drain message!"));
		return;
	}

	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Received DS provider drain message (AMS example); Shutting down the server now!"));
	UnregisterServer(NAME_GameSession);
}
#pragma endregion

#pragma region "DSHub Operations"
void UMultiplayerDSEssentialsSubsystemCustom::ConnectToDSHub()
{
	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server API client is null"));
		return;
	}

	ServerApiClient->ServerDSHub.SetOnServerClaimedNotificationDelegate(
		AccelByte::GameServerApi::FOnServerClaimedNotification::CreateUObject(this, &ThisClass::OnServerClaimedNotification));
	ServerApiClient->ServerDSHub.SetOnV2SessionEndedNotificationDelegate(
		AccelByte::GameServerApi::FOnV2SessionEndedNotification::CreateUObject(this, &ThisClass::OnV2SessionEndedNotification));
	ServerApiClient->ServerDSHub.SetOnConnectError(
		AccelByte::GameServerApi::FConnectError::CreateUObject(this, &ThisClass::OnDSHubConnectionError));
	ServerApiClient->ServerDSHub.SetOnConnectionClosed(
		AccelByte::GameServerApi::FConnectionClosed::CreateUObject(this, &ThisClass::OnDSHubConnectionClosed));

	if (ServerApiClient->ServerDSHub.IsConnected())
	{
		return;
	}

	FString ServerName;
	if (ServerApiClient->ServerSettings.IsValid())
	{
		ServerName = ServerApiClient->ServerSettings->DSId;
	}
	if (ServerName.IsEmpty())
	{
		ServerName = FPlatformMisc::GetEnvironmentVariable(TEXT("POD_NAME"));
	}
	if (ServerName.IsEmpty())
	{
		ServerName = FPlatformProcess::ComputerName();
	}

	ServerApiClient->ServerDSHub.Connect(ServerName);
}

void UMultiplayerDSEssentialsSubsystemCustom::DisconnectFromDSHub() const
{
	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		return;
	}

	ServerApiClient->ServerDSHub.SetOnServerClaimedNotificationDelegate(AccelByte::GameServerApi::FOnServerClaimedNotification());
	ServerApiClient->ServerDSHub.SetOnV2SessionEndedNotificationDelegate(AccelByte::GameServerApi::FOnV2SessionEndedNotification());
	ServerApiClient->ServerDSHub.SetOnConnectError(AccelByte::GameServerApi::FConnectError());
	ServerApiClient->ServerDSHub.SetOnConnectionClosed(AccelByte::GameServerApi::FConnectionClosed());

	if (ServerApiClient->ServerDSHub.IsConnected())
	{
		ServerApiClient->ServerDSHub.Disconnect();
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnDSHubConnectionError(const FString& ErrorMessage)
{
	UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Failed to connect to DSHub. Message: %s"), *ErrorMessage)
}

void UMultiplayerDSEssentialsSubsystemCustom::OnDSHubConnectionClosed(int32 StatusCode, const FString& Reason, bool bWasClean)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("DSHub disconnected. StatusCode: %d, Reason: %s, WasClean: %s"),
		StatusCode, *Reason, bWasClean ? TEXT("TRUE") : TEXT("FALSE"))
}

void UMultiplayerDSEssentialsSubsystemCustom::OnV2SessionEnded(const FName SessionName)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Received DS provider session ended notification (AMS example); Shutting down the server!"));

	if (GetWorld(); AAccelByteWarsGameMode* GameMode = Cast<AAccelByteWarsGameMode>(GetWorld()->GetAuthGameMode()))
	{
		GameMode->CloseGame(TEXT("Receive DS provider session ended notification (AMS example)"));
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnV2SessionEndedNotification(const FAccelByteModelsSessionEndedNotification& Notification)
{
	FName SessionName = NAME_GameSession;
	if (ABSessionInt)
	{
		if (FNamedOnlineSession* Session = ABSessionInt->GetNamedSessionById(Notification.Session_id))
		{
			SessionName = Session->SessionName;
		}
	}

	OnV2SessionEnded(SessionName);
}

void UMultiplayerDSEssentialsSubsystemCustom::OnServerClaimedNotification(const FAccelByteModelsServerClaimedNotification& Notification)
{
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Server claimed for session ID: %s; Setting session ready via Session API"), *Notification.Session_id)

	if (Notification.Session_id.IsEmpty())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Session ID is empty; cannot set session ready"));
		return;
	}

	PendingClaimedSessionId = Notification.Session_id;
	BootstrapClaimedSessionIntoOSS(Notification.Session_id);

	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server API client is null"));
		return;
	}

	ServerApiClient->ServerSession.GetGameSessionDetails(
		Notification.Session_id,
		THandler<FAccelByteModelsV2GameSession>::CreateUObject(this, &ThisClass::OnGetClaimedSessionSuccess),
		FErrorHandler::CreateUObject(this, &ThisClass::OnGetClaimedSessionError));
}

void UMultiplayerDSEssentialsSubsystemCustom::BootstrapClaimedSessionIntoOSS(const FString& ClaimedSessionId) const
{
	if (!ABSessionInt)
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Session interface is null; cannot bootstrap claimed session into OSS"));
		return;
	}

	if (ClaimedSessionId.IsEmpty())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Claimed session ID is empty; cannot bootstrap claimed session into OSS"));
		return;
	}

	// Keep OSS session/auth modules aligned with the dedicated server claim flow.
	if (ABSessionInt->GetNamedSession(NAME_GameSession) != nullptr)
	{
		ABSessionInt->TriggerOnServerReceivedSessionDelegates(NAME_GameSession);
		return;
	}

		// TODO [damar]: GetServerClaimedSession is protected and is responsible for caching claimed-session data in OSS.
		// For this Custom DSProvider illustration, an equivalent bootstrap is still needed so OSS-dependent server modules can read session data.
		// If you want to test the OSS path directly, expose GetServerClaimedSession as public and uncomment the line below.
	// if (!ABSessionInt->GetServerClaimedSession(NAME_GameSession, ClaimedSessionId))
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Failed to request claimed session bootstrap through OSS for SessionId: %s"), *ClaimedSessionId);
	}
}

void UMultiplayerDSEssentialsSubsystemCustom::OnGetClaimedSessionSuccess(const FAccelByteModelsV2GameSession& SessionInfo)
{
	ClaimedSessionCache = MakeShared<FAccelByteModelsV2GameSession>(SessionInfo);

	const FString ClaimedSessionId = !SessionInfo.ID.IsEmpty() ? SessionInfo.ID : PendingClaimedSessionId;
	if (ClaimedSessionId.IsEmpty())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Claimed session ID is empty after GetGameSessionDetails; cannot set session ready"));
		return;
	}

	const auto ServerApiClient = GetServerApiClient();
	if (!ServerApiClient.IsValid())
	{
		UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Server API client is null"));
		return;
	}

	ServerApiClient->ServerSession.SendDSSessionReady(
		ClaimedSessionId,
		true,
		FVoidHandler::CreateUObject(this, &ThisClass::OnSetSessionReadyComplete),
		FErrorHandler::CreateLambda([](int32 ErrorCode, const FString& ErrorMessage)
			{
				UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Set session ready failed. Code: %d, Message: %s"), ErrorCode, *ErrorMessage);
			}));
}

void UMultiplayerDSEssentialsSubsystemCustom::OnGetClaimedSessionError(int32 ErrorCode, const FString& ErrorMessage)
{
	UE_LOG_MultiplayerDSEssentials(Warning, TEXT("Get claimed session details failed. Code: %d, Message: %s"), ErrorCode, *ErrorMessage)
}

void UMultiplayerDSEssentialsSubsystemCustom::OnSetSessionReadyComplete()
{
	PendingClaimedSessionId.Empty();
	UE_LOG_MultiplayerDSEssentials(Log, TEXT("Set session ready complete, succeeded: TRUE"))
}
#pragma endregion

TSharedPtr<FAccelByteModelsV2GameSession> UMultiplayerDSEssentialsSubsystemCustom::GetSessionInfo(const FName SessionName) const
{
	if (!ABSessionInt)
	{
		return ClaimedSessionCache;
	}

	const FNamedOnlineSession* Session = ABSessionInt->GetNamedSession(SessionName);
	if (!Session)
	{
		return ClaimedSessionCache;
	}

	const TSharedPtr<FOnlineSessionInfoAccelByteV2> SessionInfo = StaticCastSharedPtr<FOnlineSessionInfoAccelByteV2>(Session->SessionInfo);
	if (!SessionInfo)
	{
		return ClaimedSessionCache;
	}

	const TSharedPtr<FAccelByteModelsV2GameSession> BackendSession = SessionInfo->GetBackendSessionDataAsGameSession();
	return BackendSession.IsValid() ? BackendSession : ClaimedSessionCache;
}

TSharedPtr<AccelByte::FServerApiClient, ESPMode::ThreadSafe> UMultiplayerDSEssentialsSubsystemCustom::GetServerApiClient() const
{
	const FOnlineSubsystemAccelByte* ABSubsystem = static_cast<FOnlineSubsystemAccelByte*>(Online::GetSubsystem(GetWorld()));
	if (!ABSubsystem)
	{
		return nullptr;
	}

	const auto AccelByteInstance = ABSubsystem->GetAccelByteInstance().Pin();
	if (!AccelByteInstance.IsValid())
	{
		return nullptr;
	}

	return AccelByteInstance->GetServerApiClient();
}
