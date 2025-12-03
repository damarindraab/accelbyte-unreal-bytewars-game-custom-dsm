// Fill out your copyright notice in the Description page of Project Settings.


#include "AccelByteEACPolicyInstance.h"

#include "AccelByteEACPolicy.h"
#include "eos_sdk.h"
#include "IOnlineSubsystemEOS.h"
#include "OnlineSubsystemNames.h"
#include "OnlineSubsystemUtils.h"
#include "OnlineSessionInterfaceV2AccelByte.h"
#include "IEOSSDKManager.h"
#include "eos_anticheatclient.h"
#include "eos_anticheatserver.h"
#include "OnlineSubsystemAccelByte.h"
#include "OnlineSubsystemTypes.h"
#include "Api/AccelByteEacApi.h"
#include "OnlineSubsystem.h"
#include "GameServerApi/AccelByteServerEacApi.h"

#if UE_BUILD_DEVELOPMENT
static FAutoConsoleCommandWithWorldAndArgs GSimulateAntiCheatViolationPublic(
	TEXT("AB.EAC.SimulateViolationPublic"),  TEXT("Simulate violation and report to public endpoint"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAccelByteEACPolicyInstance* EacPolicy = World->GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
		TArray<FUniqueNetIdRepl> OutKeys;
		EacPolicy->RegisteredClients.GenerateKeyArray(OutKeys);
		UAccelByteEACPolicyInstance::FRegisteredClient* Client = EacPolicy->RegisteredClients.Find(OutKeys[OutKeys.Num() - 1]);
		EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo Violation;
		Violation.ClientAction = EOS_EAntiCheatCommonClientAction::EOS_ACCCA_RemovePlayer;
		Violation.ActionReasonCode = EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_TemporaryBanned;
		Violation.ClientHandle = Client;
		EacPolicy->HandlePeerActionRequired(Violation);
	})
);

static FAutoConsoleCommandWithWorldAndArgs GSimulateAntiCheatIntegrityViolation(
	TEXT("AB.EAC.SimulateIntegrityViolation"),  TEXT("Simulate violation and report to public endpoint"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		EOS_AntiCheatClient_OnClientIntegrityViolatedCallbackInfo Integrity;
		Integrity.ViolationMessage = "test integrity violation";
		Integrity.ViolationType = EOS_EAntiCheatClientViolationType::EOS_ACCVT_InternalAntiCheatViolation;
		World->GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>()->HandleIntegrityViolation(Integrity);
	})
);

static TAutoConsoleVariable<bool> CVarSimulateAuthenticationViolation(
	TEXT("AB.EAC.SimulateAuthViolation"),
	false,
	TEXT("Set to true to simulate auth violation")
);
#endif

void UAccelByteEACPolicyInstance::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	IOnlineSubsystem* OnlineSub = Online::GetSubsystem(GetWorld(), EOS_SUBSYSTEM);
	IOnlineSubsystemEOS* EOSSubsystem = static_cast<IOnlineSubsystemEOS*>(OnlineSub);

	IEOSPlatformHandlePtr PlatformHandle = EOSSubsystem->GetEOSPlatformHandle();
	AntiCheatClientHandle = EOS_Platform_GetAntiCheatClientInterface(*PlatformHandle);
	AntiCheatServerHandle = EOS_Platform_GetAntiCheatServerInterface(*PlatformHandle);

	if (AntiCheatClientHandle == nullptr && AntiCheatServerHandle == nullptr)
	{
		ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("ABTEST: ANTI CHEAT NULLPTR"));
		return;
	}

	ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("ABTEST: ANTI CHEAT VALID"));
	
	FOnlineSubsystemAccelByte* OnlineSubAccelByte = static_cast<FOnlineSubsystemAccelByte*>(Online::GetSubsystem(GetWorld()));
	if(!OnlineSubAccelByte)
	{
		ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("ABTEST: Unable to get AccelByte Online Interface"));
		return;
	}

	IdentityAccelByte = StaticCastSharedPtr<FOnlineIdentityAccelByte>(OnlineSubAccelByte->GetIdentityInterface());
	
	check(EOSSubsystem)

	IdentityEOS = EOSSubsystem->GetIdentityInterface();
	check(IdentityEOS)

	if (!IsRunningDedicatedServer())
	{
		IdentityAccelByte->AddOnLoginCompleteDelegate_Handle(0, FOnLoginCompleteDelegate::CreateUObject(this, &ThisClass::OnAccelByteLoginCompleted));
		IdentityEOS->AddOnLoginCompleteDelegate_Handle(0, FOnLoginCompleteDelegate::CreateUObject(this, &ThisClass::OnEpicLoginCompleted));
	}
}

bool UAccelByteEACPolicyInstance::RegisterClient(FUniqueNetIdRepl PlayerId, const FString& ProductUserId, APlayerController* PlayerController /*= nullptr*/)
{
	if (!IsRunningDedicatedServer() || AntiCheatServerHandle == nullptr)
	{
		return false;
	}

	if (ProductUserId.IsEmpty())
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC RegisterClient failed: empty ProductUserId for %s"), *PlayerId->ToString());
		return false;
	}

	const FTCHARToUTF8 ProductIdUtf8(*ProductUserId);
	ProductUserIdHandle = EOS_ProductUserId_FromString(ProductIdUtf8.Get());
	if (ProductUserIdHandle == nullptr)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC RegisterClient failed: invalid ProductUserId %s"), *ProductUserId);
		return false;
	}

	FRegisteredClient& Entry = RegisteredClients.FindOrAdd(PlayerId);
	Entry.UniqueId = PlayerId.GetV1(); // store for reference
	Entry.PlayerController = PlayerController;
	Entry.ProductUserId = ProductUserIdHandle;

	EOS_AntiCheatServer_RegisterClientOptions Options{};
	Options.ApiVersion = EOS_ANTICHEATSERVER_REGISTERCLIENT_API_LATEST;
	Options.ClientType = EOS_EAntiCheatCommonClientType::EOS_ACCCT_ProtectedClient;
	Options.ClientHandle = &Entry; // stable pointer while stored in map
	Options.UserId = ProductUserIdHandle;

	const EOS_EResult Result = EOS_AntiCheatServer_RegisterClient(AntiCheatServerHandle, &Options);
	if (Result != EOS_EResult::EOS_Success)
	{
		RegisteredClients.Remove(PlayerId);
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC RegisterClient failed for %s, Result: %d"), *PlayerId->ToString(), static_cast<int32>(Result));
		return false;
	}

	return true;
}

void UAccelByteEACPolicyInstance::UnregisterClient(FUniqueNetIdRepl PlayerId)
{
	if (!IsRunningDedicatedServer() || AntiCheatServerHandle == nullptr)
	{
		return;
	}

	FRegisteredClient* Entry = RegisteredClients.Find(PlayerId);
	if (!Entry)
	{
		return;
	}

	EOS_AntiCheatServer_UnregisterClientOptions Options{};
	Options.ApiVersion = EOS_ANTICHEATSERVER_UNREGISTERCLIENT_API_LATEST;
	Options.ClientHandle = Entry;
	EOS_AntiCheatServer_UnregisterClient(AntiCheatServerHandle, &Options);

	RegisteredClients.Remove(PlayerId);
}

void UAccelByteEACPolicyInstance::BeginSession(bool bIsP2PSession)
{
	if(!IsAntiCheatInitialized())
	{
		ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("ABTEST: Unable to BeginSession. Anti Cheat is not initialized"));
		return;
	}
	
	if(!IsRunningDedicatedServer() && bIsP2PSession)
	{
		{
			MessageToPeerNotify.Owner = this;
			EOS_AntiCheatClient_AddNotifyMessageToPeerOptions Options = {};
			Options.ApiVersion = EOS_ANTICHEATCLIENT_ADDNOTIFYMESSAGETOPEER_API_LATEST;
			MessageToPeerNotify.Id = EOS_AntiCheatClient_AddNotifyMessageToPeer(AntiCheatClientHandle, &Options, &MessageToPeerNotify, &FMessageToPeerNotify::Trampoline);
			if (MessageToPeerNotify.Id == EOS_INVALID_NOTIFICATIONID)
			{
				return;
			}
		}
		
		{ // PEER
			ClientViolationNotify.Owner = this;
			EOS_AntiCheatClient_AddNotifyPeerActionRequiredOptions Opt{};
			Opt.ApiVersion = EOS_ANTICHEATCLIENT_ADDNOTIFYPEERACTIONREQUIRED_API_LATEST;

			ClientViolationNotify.Id = EOS_AntiCheatClient_AddNotifyPeerActionRequired(AntiCheatClientHandle, &Opt, &ClientViolationNotify, &FClientViolationNotify::Trampoline);
		}

		{ // Start session
			EOS_AntiCheatClient_BeginSessionOptions Options = {};
			Options.ApiVersion = EOS_ANTICHEATCLIENT_BEGINSESSION_API_LATEST;
         	Options.LocalUserId = ProductUserIdHandle;
			Options.Mode = EOS_EAntiCheatClientMode::EOS_ACCM_PeerToPeer;
			const EOS_EResult Result = EOS_AntiCheatClient_BeginSession(AntiCheatClientHandle, &Options);
			if (Result == EOS_EResult::EOS_Success)
			{
				ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("Begin Session for P2P success"));
			}
			else
			{
				ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Begin Session for P2P Failed: %d"), static_cast<int32>(Result));
			}
		}
	}
	else if(!IsRunningDedicatedServer())
	{
		{ // Messaging
			MessageToServerNotify.Owner = this;
			EOS_AntiCheatClient_AddNotifyMessageToServerOptions Options = {};
			Options.ApiVersion = EOS_ANTICHEATCLIENT_ADDNOTIFYMESSAGETOSERVER_API_LATEST;
			MessageToServerNotify.Id = EOS_AntiCheatClient_AddNotifyMessageToServer(AntiCheatClientHandle, &Options, &MessageToServerNotify, &FMessageToServerNotify::Trampoline);
		}

#if UE_BUILD_DEVELOPMENT
		if (!CVarSimulateAuthenticationViolation.GetValueOnGameThread())
#endif
		{ // Start session
         	EOS_AntiCheatClient_BeginSessionOptions Options = {};
         	Options.ApiVersion = EOS_ANTICHEATCLIENT_BEGINSESSION_API_LATEST;
         	Options.Mode = EOS_EAntiCheatClientMode::EOS_ACCM_ClientServer;
         	Options.LocalUserId = ProductUserIdHandle;
			const EOS_EResult Result = EOS_AntiCheatClient_BeginSession(AntiCheatClientHandle, &Options);
			if (Result == EOS_EResult::EOS_Success)
			{
				ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("Begin Session for game client success, listen to messages"));
			}
			else
			{
				ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Begin Session for game client Failed: %d"), static_cast<int32>(Result));
			}
		}
	}
	else
	{
		{ // Messaging
			MessageToClientNotify.Owner = this;
			EOS_AntiCheatServer_AddNotifyMessageToClientOptions Options = {};
			Options.ApiVersion = EOS_ANTICHEATSERVER_ADDNOTIFYMESSAGETOCLIENT_API_LATEST;
			MessageToClientNotify.Id = EOS_AntiCheatServer_AddNotifyMessageToClient(AntiCheatServerHandle, &Options, &MessageToClientNotify, &FMessageToClientNotify::Trampoline);
		}
		
		{ // ClientAction
			ClientViolationNotify.Owner = this;
			EOS_AntiCheatServer_AddNotifyClientActionRequiredOptions Options{};
			Options.ApiVersion = EOS_ANTICHEATSERVER_ADDNOTIFYCLIENTACTIONREQUIRED_API_LATEST;
			ClientViolationNotify.Id = EOS_AntiCheatServer_AddNotifyClientActionRequired(AntiCheatServerHandle, &Options, &ClientViolationNotify, &FClientViolationNotify::Trampoline);
		}

		{ // Start session
			EOS_AntiCheatServer_BeginSessionOptions Options = {};
			Options.ApiVersion = EOS_ANTICHEATSERVER_BEGINSESSION_API_LATEST;
			Options.RegisterTimeoutSeconds = EOS_ANTICHEATSERVER_BEGINSESSION_MAX_REGISTERTIMEOUT;
			Options.ServerName = "AccelByte EAC Session";
			Options.bEnableGameplayData = EOS_FALSE;
			Options.LocalUserId = nullptr;
			const EOS_EResult Result = EOS_AntiCheatServer_BeginSession(AntiCheatServerHandle, &Options);
			if (Result == EOS_EResult::EOS_Success)
			{
				ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("Begin Session for DS success"));
			}
			else
			{
				ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Begin Session for DS Failed: %d"), static_cast<int32>(Result));
			}
		}
	}
	bIsCurrentSessionP2P = bIsP2PSession;
	bIsSessionStarted = true;
}

void UAccelByteEACPolicyInstance::EndSession()
{
	if(!IsAntiCheatInitialized())
	{
		ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("ABTEST: Unable to BeginSession. Anti Cheat is not initialized"));
		return;
	}
	
	if(!IsRunningDedicatedServer() && bIsCurrentSessionP2P)
	{
		EOS_AntiCheatClient_EndSessionOptions Options = {};
		Options.ApiVersion = EOS_ANTICHEATCLIENT_ENDSESSION_API_LATEST;
		EOS_AntiCheatClient_EndSession(AntiCheatClientHandle, &Options);
	}
	else if (!IsRunningDedicatedServer())
	{
		EOS_AntiCheatClient_RemoveNotifyMessageToServer(AntiCheatClientHandle, MessageToServerNotify.Id);
		EOS_AntiCheatClient_EndSessionOptions Options = {};
		Options.ApiVersion = EOS_ANTICHEATCLIENT_ENDSESSION_API_LATEST;
		EOS_AntiCheatClient_EndSession(AntiCheatClientHandle, &Options);
	}
	else
	{
		EOS_AntiCheatServer_RemoveNotifyMessageToClient(AntiCheatServerHandle, MessageToClientNotify.Id);
		EOS_AntiCheatServer_RemoveNotifyClientActionRequired(AntiCheatServerHandle, ClientViolationNotify.Id);

		EOS_AntiCheatServer_EndSessionOptions Options = {};
		Options.ApiVersion = EOS_ANTICHEATSERVER_ENDSESSION_API_LATEST;
		EOS_AntiCheatServer_EndSession(AntiCheatServerHandle, &Options);
	}
}

bool UAccelByteEACPolicyInstance::IsAntiCheatInitialized() const
{
	if (IsRunningDedicatedServer())
	{
		return AntiCheatServerHandle != nullptr;
	}
	return AntiCheatClientHandle != nullptr;
}

void UAccelByteEACPolicyInstance::HandleIntegrityViolation(const EOS_AntiCheatClient_OnClientIntegrityViolatedCallbackInfo& Data)
{
	if(IdentityAccelByte->GetLoginStatus(0) != ELoginStatus::LoggedIn)
	{
		return;
	}
	FUniqueNetIdAccelByteUserPtr AccelByteId = StaticCastSharedPtr<const FUniqueNetIdAccelByteUser>(IdentityAccelByte->GetUniquePlayerId(0));
	FAccelByteEacServiceEACIntegrityReportRequest Request;
	Request.UserId = AccelByteId->GetAccelByteId();
	Request.ViolationMessage = StringCast<TCHAR>(Data.ViolationMessage).Get();
	Request.ViolationType = ConvertIntegrityViolationType(Data.ViolationType);
	
	IdentityAccelByte->GetApiClient(0)->GetApi<AccelByte::Api::Eac>().AntiCheatServiceReportClientIntegrityViolation(Request, {}, {});
}

void UAccelByteEACPolicyInstance::HandleClientViolation(const EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo& Data)
{
	if(IdentityAccelByte->GetLoginStatus(0) != ELoginStatus::LoggedIn)
	{
		return;
	}
	if(IsRunningDedicatedServer())
	{
		FString AccelByteId;
		if (const FRegisteredClient* ClientInfo = reinterpret_cast<FRegisteredClient*>(Data.ClientHandle))
		{
			FUniqueNetIdAccelByteUserRef UserRef = FUniqueNetIdAccelByteUser::Cast(*ClientInfo->UniqueId);
			AccelByteId = UserRef->GetAccelByteId();

			if(Data.ClientAction == EOS_EAntiCheatCommonClientAction::EOS_ACCCA_RemovePlayer)
			{
				OnPlayerRemoveActionDelegate.Broadcast(ClientInfo->PlayerController.Get());
			}
		}
		
		FOnlineSubsystemAccelByte* OnlineSubAccelByte = static_cast<FOnlineSubsystemAccelByte*>(Online::GetSubsystem(GetWorld()));
		check(OnlineSubAccelByte)
		FOnlineSessionV2AccelBytePtr SessionV2AccelByte = StaticCastSharedPtr<FOnlineSessionV2AccelByte>(OnlineSubAccelByte->GetSessionInterface());
		check(SessionV2AccelByte)
		FNamedOnlineSession* OnlineSession = SessionV2AccelByte->GetNamedSession(NAME_GameSession);
		check(OnlineSession)
		FString SessionId = OnlineSession->GetSessionIdStr();
		check(!SessionId.IsEmpty())

		FAccelByteEacServiceEACReportRequest Request;
		Request.UserId = AccelByteId;
		Request.ClientActionDetailsReasonString = StringCast<TCHAR>(Data.ActionReasonDetailsString).Get();
		Request.ClientActionReason = ConvertClientActionViolationType(Data.ActionReasonCode);
		Request.SessionId = SessionId;
	
		OnlineSubAccelByte->GetAccelByteInstance().Pin()->GetServerApiClient()->GetServerApiPtr<AccelByte::GameServerApi::Eac>()->AntiCheatServiceReportAdminViolation(Request, {}, {});
	}
}

void UAccelByteEACPolicyInstance::HandlePeerActionRequired(const EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo& Data)
{
	if(IdentityAccelByte->GetLoginStatus(0) != ELoginStatus::LoggedIn)
	{
		return;
	}
	FString AccelByteId;
	if (const FRegisteredClient* ClientInfo = reinterpret_cast<FRegisteredClient*>(Data.ClientHandle))
	{
		FUniqueNetIdAccelByteUserRef UserRef = FUniqueNetIdAccelByteUser::Cast(*ClientInfo->UniqueId);
		AccelByteId = UserRef->GetAccelByteId();
	}

	FOnlineSubsystemAccelByte* OnlineSubAccelByte = static_cast<FOnlineSubsystemAccelByte*>(Online::GetSubsystem(GetWorld()));
	check(OnlineSubAccelByte)
	FOnlineSessionV2AccelBytePtr SessionV2AccelByte = StaticCastSharedPtr<FOnlineSessionV2AccelByte>(OnlineSubAccelByte->GetSessionInterface());
	check(SessionV2AccelByte)
	FNamedOnlineSession* OnlineSession = SessionV2AccelByte->GetNamedSession(NAME_GameSession);
	check(OnlineSession)
	FString SessionId = OnlineSession->GetSessionIdStr();
	check(!SessionId.IsEmpty())

	FAccelByteEacServiceEACReportRequest Request;
	Request.UserId = AccelByteId;
	Request.ClientActionDetailsReasonString = StringCast<TCHAR>(Data.ActionReasonDetailsString).Get();
	Request.ClientActionReason = ConvertClientActionViolationType(Data.ActionReasonCode);
	Request.SessionId = SessionId;

	IdentityAccelByte->GetApiClient(0)->GetApi<AccelByte::Api::Eac>().AntiCheatServiceReportPublicViolation(Request, {}, {});
}

void UAccelByteEACPolicyInstance::HandleMessageToPeer(const EOS_AntiCheatCommon_OnMessageToClientCallbackInfo& Data)
{
	const TArray<uint8> MessagePayload = ConvertMessageDataToArray(Data.MessageData, Data.MessageDataSizeBytes);
	APlayerController* PlayerController = nullptr;
	if (const FRegisteredClient* ClientInfo = reinterpret_cast<FRegisteredClient*>(Data.ClientHandle))
	{
		PlayerController = ClientInfo->PlayerController.Get();
	}

	OnMessageToPeer.Broadcast(PlayerController, MessagePayload);
}

void UAccelByteEACPolicyInstance::HandleMessageToServer(const EOS_AntiCheatClient_OnMessageToServerCallbackInfo& Data)
{
	const TArray<uint8> MessagePayload = ConvertMessageDataToArray(Data.MessageData, Data.MessageDataSizeBytes);
	OnMessageToServer.Broadcast(MessagePayload);
}

void UAccelByteEACPolicyInstance::HandleMessageToClient(const EOS_AntiCheatCommon_OnMessageToClientCallbackInfo& Data)
{
	const TArray<uint8> MessagePayload = ConvertMessageDataToArray(Data.MessageData, Data.MessageDataSizeBytes);
	APlayerController* PlayerController = nullptr;
	if (const FRegisteredClient* ClientInfo = reinterpret_cast<FRegisteredClient*>(Data.ClientHandle))
	{
		PlayerController = ClientInfo->PlayerController.Get();
	}

	OnMessageToClient.Broadcast(PlayerController, MessagePayload);
}

bool UAccelByteEACPolicyInstance::ReceiveMessageFromServer(const TArray<uint8>& MessageData)
{
	if (AntiCheatClientHandle == nullptr || MessageData.Num() == 0)
	{
		return false;
	}

	EOS_AntiCheatClient_ReceiveMessageFromServerOptions Options{};
	Options.ApiVersion = EOS_ANTICHEATCLIENT_RECEIVEMESSAGEFROMSERVER_API_LATEST;
	Options.Data = MessageData.GetData();
	Options.DataLengthBytes = static_cast<uint32>(MessageData.Num());

	const EOS_EResult Result = EOS_AntiCheatClient_ReceiveMessageFromServer(AntiCheatClientHandle, &Options);
	if (Result != EOS_EResult::EOS_Success)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC ReceiveMessageFromServer failed: %d"), static_cast<int32>(Result));
		return false;
	}
	ACCELBYTE_EAC_POLICY_LOG(Verbose, TEXT("Processed message from server (%d bytes)"), MessageData.Num());

	return true;
}

bool UAccelByteEACPolicyInstance::ReceiveMessageFromClient(FUniqueNetIdRepl PlayerId, const TArray<uint8>& MessageData)
{
	FRegisteredClient* Client = RegisteredClients.Find(PlayerId);
	if (AntiCheatServerHandle == nullptr || MessageData.Num() == 0 || !Client)
	{
		return false;
	}

	EOS_AntiCheatServer_ReceiveMessageFromClientOptions Options{};
	Options.ApiVersion = EOS_ANTICHEATSERVER_RECEIVEMESSAGEFROMCLIENT_API_LATEST;
	Options.ClientHandle = Client;
	Options.Data = MessageData.GetData();
	Options.DataLengthBytes = static_cast<uint32>(MessageData.Num());

	const EOS_EResult Result = EOS_AntiCheatServer_ReceiveMessageFromClient(AntiCheatServerHandle, &Options);
	if (Result != EOS_EResult::EOS_Success)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC ReceiveMessageFromClient failed: %d"), static_cast<int32>(Result));
		return false;
	}

	ACCELBYTE_EAC_POLICY_LOG(Verbose, TEXT("Processed message from client %s (%d bytes)"), *PlayerId->ToString(), MessageData.Num());
	return true;
}

bool UAccelByteEACPolicyInstance::ReceiveMessageFromPeer(FUniqueNetIdRepl PlayerId, const TArray<uint8>& MessageData)
{
	FRegisteredClient* Client = RegisteredClients.Find(PlayerId);
	if (AntiCheatClientHandle == nullptr || MessageData.Num() == 0 || !Client)
	{
		return false;
	}

	EOS_AntiCheatClient_ReceiveMessageFromPeerOptions Options{};
	Options.ApiVersion = EOS_ANTICHEATCLIENT_RECEIVEMESSAGEFROMPEER_API_LATEST;
	Options.PeerHandle = Client;
	Options.Data = MessageData.GetData();
	Options.DataLengthBytes = static_cast<uint32>(MessageData.Num());

	const EOS_EResult Result = EOS_AntiCheatClient_ReceiveMessageFromPeer(AntiCheatClientHandle, &Options);
	if (Result != EOS_EResult::EOS_Success)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("EAC ReceiveMessageFromPeer failed: %d"), static_cast<int32>(Result));
		return false;
	}

	ACCELBYTE_EAC_POLICY_LOG(Verbose, TEXT("Processed message from peer %s (%d bytes)"), *PlayerId->ToString(), MessageData.Num());
	return true;
}

void UAccelByteEACPolicyInstance::SimulateAdminViolation()
{
	if (!IsRunningDedicatedServer())
	{
		ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Not in dedicated server!"))
		return;
	}
	TArray<FUniqueNetIdRepl> OutKeys;
	RegisteredClients.GenerateKeyArray(OutKeys);
	// Randomly select one client
	FRegisteredClient* Client = RegisteredClients.Find(OutKeys[OutKeys.Num() - 1]);
	EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo Violation;
	Violation.ClientAction = EOS_EAntiCheatCommonClientAction::EOS_ACCCA_RemovePlayer;
	Violation.ActionReasonCode = EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_TemporaryBanned;
	Violation.ClientHandle = Client;
	HandleClientViolation(Violation);
}

void UAccelByteEACPolicyInstance::LoginToEpic(int32 LocalUserNum)
{
	IOnlineSubsystemEOS* EOSSubsystem = static_cast<IOnlineSubsystemEOS*>(Online::GetSubsystem(GetWorld(), EOS_SUBSYSTEM));
	if (EOSSubsystem == nullptr)
	{
		return;
	}

	FOnlineAccountCredentials EpicCreds;
	EpicCreds.Type = TEXT("AccelByte:OpenIdAccessToken");
	EpicCreds.Token = IdentityAccelByte->GetAuthToken(LocalUserNum);

	EOSSubsystem->GetIdentityInterface()->Login(LocalUserNum, EpicCreds);
}

void UAccelByteEACPolicyInstance::OnAccelByteLoginCompleted(int LocalUserNum, bool bSuccessful, const FUniqueNetId& UniqueNetId, const FString& Error)
{
	if (!bSuccessful)
	{
		return;
	}

	check(Online::GetSubsystem(GetWorld(), ACCELBYTE_SUBSYSTEM));

	IdentityAccelByte->GetApiClient(LocalUserNum)->GetUserApi().Pin()->GetData(THandler<FAccountUserData>::CreateUObject(this, &ThisClass::OnGetUserData, LocalUserNum),
		FErrorHandler::CreateWeakLambda(this, [LocalUserNum](int32 ErrCode, const FString& ErrMsg)
		{
			ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Unable to gather user data for LocalUserNum %d! [%d] %s"), LocalUserNum, ErrCode, *ErrMsg);
		})
	);
}

void UAccelByteEACPolicyInstance::OnEpicLoginCompleted(int LocalUserNum, bool bWasSuccessful, const FUniqueNetId& UniqueNetId, const FString& Error)
{
	if (!bWasSuccessful)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("Failed to login to EOS  for LocalUserNum %d: %s"), LocalUserNum, *Error);
		return;
	}
	
	IOnlineSubsystemEOS* EOSSubsystem = static_cast<IOnlineSubsystemEOS*>(Online::GetSubsystem(GetWorld(), EOS_SUBSYSTEM));
	check(EOSSubsystem)

	FString AccountId, ProductId;
	UniqueNetId.ToString().Split(TEXT("|"), &AccountId, &ProductId);

	// Cache the logged in product user id handle for upcoming anti-cheat calls
	const FTCHARToUTF8 ProductIdUtf8(*ProductId);
	ProductUserIdHandle = EOS_ProductUserId_FromString(ProductIdUtf8.Get());
	if (ProductUserIdHandle == nullptr)
	{
		ACCELBYTE_EAC_POLICY_LOG(Warning, TEXT("Failed to parse ProductUserId from EOS UniqueNetId for LocalUserNum %d"), LocalUserNum);
		return;
	}

	ACCELBYTE_EAC_POLICY_LOG(Log, TEXT("EOS user logged in: %s"), *UniqueNetId.ToDebugString());
}

void UAccelByteEACPolicyInstance::OnGetUserData(const FAccountUserData& AccountUserData, int32 LocalUserNum)
{
	if(!AccountUserData.DisplayName.IsEmpty())
	{
		LoginToEpic(LocalUserNum);
		return;
	}

	// In EOS Open ID, Display Name must be filled. This will auto generate Display Name with format Player_UID
	FUserUpdateRequest UpdateRequest;
	UpdateRequest.DisplayName = FString::Printf(TEXT("Player-%s"), *AccountUserData.UserId.Left(4));
	UpdateRequest.UniqueDisplayName = FString::Printf(TEXT("%s-%04d"), *AccountUserData.UserId.Left(7), FMath::RandRange(0, 9999));
	IdentityAccelByte->GetApiClient(LocalUserNum)->GetUserApi().Pin()->UpdateUser(
		UpdateRequest, 
		THandler<FAccountUserData>::CreateUObject(this, &ThisClass::OnUpdateDisplayNameCompleted, LocalUserNum),
		FErrorHandler::CreateWeakLambda(this, [LocalUserNum](int32 ErrCode, const FString& ErrMsg)
	{
		ACCELBYTE_EAC_POLICY_LOG(Error, TEXT("Unable to update user data for LocalUserNum %d! [%d] %s"), LocalUserNum, ErrCode, *ErrMsg);
	}));
}

void UAccelByteEACPolicyInstance::OnUpdateDisplayNameCompleted(const FAccountUserData& AccountUserData, int32 LocalUserNum)
{
	LoginToEpic(LocalUserNum);
}

FString UAccelByteEACPolicyInstance::ConvertIntegrityViolationType(EOS_EAntiCheatClientViolationType Type) const
{
	switch(Type)
	{
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_IntegrityCatalogNotFound:
		return TEXT("INTEGRITY_CATALOG_NOT_FOUND");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_IntegrityCatalogError:
		return TEXT("INTEGRITY_CATALOG_ERROR");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_IntegrityCatalogCertificateRevoked:
		return TEXT("INTEGRITY_CATALOG_CERTIFICATE_REVOKED");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_IntegrityCatalogMissingMainExecutable:
		return TEXT("INTEGRITY_CATALOG_MISSING_MAIN_EXECUTABLE");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_GameFileMismatch:
		return TEXT("INTEGRITY_GAME_FILE_MISMATCH");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_RequiredGameFileNotFound:
		return TEXT("INTEGRITY_REQUIRED_GAME_FILE_NOT_FOUND");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_UnknownGameFileForbidden:
		return TEXT("INTEGRITY_UNKNOWN_GAME_FILE_FORBIDDEN");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_SystemFileUntrusted:
		return TEXT("INTEGRITY_SYSTEM_FILE_UNTRUSTED");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_ForbiddenModuleLoaded:
		return TEXT("INTEGRITY_FORBIDDEN_MODULE_LOADED");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_CorruptedMemory:
		return TEXT("INTEGRITY_CORRUPTED_MEMORY");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_ForbiddenToolDetected:
		return TEXT("INTEGRITY_FORBIDDEN_TOOL_DETECTED");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_InternalAntiCheatViolation:
		return TEXT("INTEGRITY_INTERNAL_ANTI_CHEAT_VIOLATION");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_CorruptedNetworkMessageFlow:
		return TEXT("INTEGRITY_CORRUPTED_NETWORK_MESSAGE_FLOW");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_VirtualMachineNotAllowed:
		return TEXT("INTEGRITY_VIRTUAL_MACHINE_NOT_ALLOWED");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_ForbiddenSystemConfiguration:
		return TEXT("INTEGRITY_FORBIDDEN_SYSTEM_CONFIGURATION");
	case EOS_EAntiCheatClientViolationType::EOS_ACCVT_Invalid:
	default:
		return TEXT("INTEGRITY_INVALID_UNSPECIFIED");
	}
}

FString UAccelByteEACPolicyInstance::ConvertClientActionViolationType(EOS_EAntiCheatCommonClientActionReason Type) const
{
	switch(Type)
	{
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_InternalError:
		return TEXT("ACTION_INTERNAL_ERROR");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_InvalidMessage:
		return TEXT("ACTION_INVALID_MESSAGE");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_AuthenticationFailed:
		return TEXT("ACTION_AUTHENTICATION_FAILED");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_NullClient:
		return TEXT("ACTION_NULL_CLIENT");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_HeartbeatTimeout:
		return TEXT("ACTION_HEARTBEAT_TIMEOUT");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_ClientViolation:
		return TEXT("ACTION_CLIENT_VIOLATION");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_BackendViolation:
		return TEXT("ACTION_BACKEND_VIOLATION");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_TemporaryCooldown:
		return TEXT("ACTION_TEMPORARY_COOLDOWN");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_TemporaryBanned:
		return TEXT("ACTION_TEMPORARY_BANNED");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_PermanentBanned:
		return TEXT("ACTION_PERMANENT_BANNED");
	case EOS_EAntiCheatCommonClientActionReason::EOS_ACCCAR_Invalid:
	default:
		return TEXT("ACTION_INVALID_UNSPECIFIED");
	}
}

TArray<uint8> UAccelByteEACPolicyInstance::ConvertMessageDataToArray(const void* MessageData, uint32_t MessageSizeBytes) const
{
	TArray<uint8> OutArray;
	if (MessageData != nullptr && MessageSizeBytes > 0)
	{
		OutArray.SetNumUninitialized(MessageSizeBytes);
		FMemory::Memcpy(OutArray.GetData(), MessageData, MessageSizeBytes);
	}
	return OutArray;
}
