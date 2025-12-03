// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "eos_anticheatclient_types.h"
#include "eos_anticheatserver_types.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "OnlineIdentityInterfaceAccelByte.h"
#include "AccelByteEACPolicyInstance.generated.h"

#undef PACKAGE_SCOPE
#ifdef AB_EAC_PACKAGE
#define PACKAGE_SCOPE public
#else
#define PACKAGE_SCOPE private
#endif

class APlayerController;

DECLARE_MULTICAST_DELEGATE_TwoParams(FAccelByteEACMessageToPeerDelegate, class APlayerController* /*PlayerController*/, const TArray<uint8>& /*MessageData*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FAccelByteEACMessageToServerDelegate, const TArray<uint8>& /*MessageData*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAccelByteEACMessageToClientDelegate, class APlayerController* /*PlayerController*/, const TArray<uint8>& /*MessageData*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FAccelByteEACPlayerRemoveActionDelegate, APlayerController* /*PlayerController*/);

#define DEFINE_EOS_NOTIFY_STRUCT(StructName, CallbackInfoType, HandlerFn) \
struct F##StructName \
{ \
	EOS_NotificationId Id = EOS_INVALID_NOTIFICATIONID; \
	TWeakObjectPtr<UAccelByteEACPolicyInstance> Owner; \
	static void Trampoline(const CallbackInfoType* Data) \
	{ \
		auto* Self = static_cast<F##StructName*>(Data->ClientData); \
		if (Self && Self->Owner.IsValid()) \
		{ \
			Self->Owner->HandlerFn(*Data); \
		} \
	} \
}; \
F##StructName StructName; \
void HandlerFn(const CallbackInfoType& Data);

/**
 * 
 */
UCLASS()
class ACCELBYTEEACPOLICY_API UAccelByteEACPolicyInstance : public UGameInstanceSubsystem {
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	void BeginSession(bool bIsP2PSession = false);
	void EndSession();
	bool IsAntiCheatInitialized() const;
	bool RegisterClient(FUniqueNetIdRepl PlayerId, const FString& ProductUserId, class APlayerController* PlayerController = nullptr);
	void UnregisterClient(FUniqueNetIdRepl PlayerId);

	// Delegates so game integration can route EOS messages on its own layer
	FAccelByteEACMessageToPeerDelegate OnMessageToPeer;
	FAccelByteEACMessageToServerDelegate OnMessageToServer;
	FAccelByteEACMessageToClientDelegate OnMessageToClient;
	FAccelByteEACPlayerRemoveActionDelegate OnPlayerRemoveActionDelegate;

	// Public endpoints so integration can feed EOS with received RPC payloads
	bool ReceiveMessageFromServer(const TArray<uint8>& MessageData);
	bool ReceiveMessageFromClient(FUniqueNetIdRepl PlayerId, const TArray<uint8>& MessageData);
	bool ReceiveMessageFromPeer(FUniqueNetIdRepl PlayerId, const TArray<uint8>& MessageData);

	// Test function to simulate violation on Dedicated Server
	void SimulateAdminViolation();

PACKAGE_SCOPE:
	// Client Integrity
	DEFINE_EOS_NOTIFY_STRUCT(IntegrityViolationNotify, EOS_AntiCheatClient_OnClientIntegrityViolatedCallbackInfo, HandleIntegrityViolation);

	// Peer
	DEFINE_EOS_NOTIFY_STRUCT(MessageToPeerNotify, EOS_AntiCheatCommon_OnMessageToClientCallbackInfo, HandleMessageToPeer);
	DEFINE_EOS_NOTIFY_STRUCT(PeerActionRequiredNotify, EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo, HandlePeerActionRequired);
	
	// Server - Client
	DEFINE_EOS_NOTIFY_STRUCT(MessageToServerNotify, EOS_AntiCheatClient_OnMessageToServerCallbackInfo, HandleMessageToServer);
	DEFINE_EOS_NOTIFY_STRUCT(MessageToClientNotify, EOS_AntiCheatCommon_OnMessageToClientCallbackInfo, HandleMessageToClient);
	DEFINE_EOS_NOTIFY_STRUCT(ClientViolationNotify, EOS_AntiCheatCommon_OnClientActionRequiredCallbackInfo, HandleClientViolation);

	struct FRegisteredClient
	{
		FUniqueNetIdPtr UniqueId;
		TWeakObjectPtr<class APlayerController> PlayerController;
		EOS_ProductUserId ProductUserId = nullptr;
	};
	
	TMap<FUniqueNetIdRepl, FRegisteredClient> RegisteredClients;
	
private:
	void LoginToEpic(int32 LocalUserNum);
	void OnAccelByteLoginCompleted(int LocalUserNum, bool bSuccessful, const FUniqueNetId& UniqueNetId, const FString& Error);
	void OnEpicLoginCompleted(int LocalUserNum, bool bWasSuccessful, const FUniqueNetId& UniqueNetId, const FString& Error);
	void OnGetUserData(const FAccountUserData& AccountUserData, int32 LocalUserNum);
	void OnUpdateDisplayNameCompleted(const FAccountUserData& AccountUserData, int32 LocalUserNum);
	
	FString ConvertIntegrityViolationType(EOS_EAntiCheatClientViolationType Type) const;
	FString ConvertClientActionViolationType(EOS_EAntiCheatCommonClientActionReason Type) const;
	TArray<uint8> ConvertMessageDataToArray(const void* MessageData, uint32_t MessageSizeBytes) const;
	
	FOnlineIdentityAccelBytePtr IdentityAccelByte;
	IOnlineIdentityPtr IdentityEOS;
	bool bIsSessionStarted = false;
	bool bIsCurrentSessionP2P = false;

	EOS_ProductUserId ProductUserIdHandle;
	EOS_HAntiCheatClient AntiCheatClientHandle = nullptr;
	EOS_HAntiCheatServer AntiCheatServerHandle = nullptr;
};

#undef DEFINE_EOS_NOTIFY_STRUCT
