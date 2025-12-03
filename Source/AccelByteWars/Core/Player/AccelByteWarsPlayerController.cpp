// Copyright (c) 2023 AccelByte Inc. All Rights Reserved.
// This is licensed software from AccelByte Inc, for limitations
// and restrictions contact your company contract manager.

#include "Core/Player/AccelByteWarsPlayerController.h"

#include "AccelByteEACPolicyInstance.h"
#include "AccelByteWarsPlayerState.h"
#include "OnlineSubsystemUtils.h"
#include "Core/GameModes/AccelByteWarsInGameGameMode.h"
#include "Core/GameStates/AccelByteWarsMainMenuGameState.h"
#include "Core/System/AccelByteWarsGameInstance.h"
#include "Core/UI/Components/Prompt/PromptSubsystem.h"
#include "Core/Utilities/AccelByteWarsUtilityLog.h"

void AAccelByteWarsPlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	
	ABPlayerHUD = Cast<AHUDPlayer>(GetHUD());
}

void AAccelByteWarsPlayerController::TriggerLobbyStart_Implementation()
{
	if (AAccelByteWarsMainMenuGameState* GameState = Cast<AAccelByteWarsMainMenuGameState>(GetWorld()->GetGameState()))
	{
		GameState->LobbyStatus = ELobbyStatus::GAME_STARTED;
	}
}

void AAccelByteWarsPlayerController::LoadingPlayerAssignment() const
{
	if (!GetWorld() || GetWorld()->bIsTearingDown) 
	{
		return;
	}

	if (const AAccelByteWarsPlayerState* AbPlayerState = static_cast<AAccelByteWarsPlayerState*>(PlayerState))
	{
		UPromptSubsystem* PromptSubsystem = GetGameInstance()->GetSubsystem<UPromptSubsystem>();

		if (AbPlayerState->bPendingTeamAssignment)
		{
			PromptSubsystem->ShowLoading(NSLOCTEXT("AccelByteWars", "authenticating_player", "Authenticating Player"));
		}
		else
		{
			PromptSubsystem->HideLoading();
		}
	}
}

void AAccelByteWarsPlayerController::OnRepNotify_ShipDesign()
{
	// Nothing needed
}

void AAccelByteWarsPlayerController::DelayedClientTravel(TSoftObjectPtr<UWorld> Level)
{
	const FString Url = Level.GetLongPackageName();
	DelayedClientTravel(Url, ETravelType::TRAVEL_Absolute);
}

void AAccelByteWarsPlayerController::DelayedClientTravel(const FString& Url, const ETravelType TravelType)
{
	if (bDelayedClientTravelStarted)
	{
		UE_LOG(LogPlayerController, Warning, TEXT("DelayedClientTravel already called. Canceling travel to %s"), *Url);
		return;
	}

	bDelayedClientTravelStarted = true;
	if (UPromptSubsystem* PromptSubsystem = GetGameInstance()->GetSubsystem<UPromptSubsystem>())
	{
		PromptSubsystem->HideLoading();
		PromptSubsystem->ShowLoading(NSLOCTEXT("AccelByteWars", "Traveling", "Travelling"));
	}
	else
	{
		UE_LOG(LogPlayerController, Warning, TEXT("Prompt Subsystem null."));
	}

	if (UAccelByteWarsGameInstance* AbGameInstance = Cast<UAccelByteWarsGameInstance>(GetGameInstance()))
	{
		AbGameInstance->OnDelayedClientTravelStarted();
	}
	else
	{
		UE_LOG(LogPlayerController, Warning, TEXT("GameInstance is not (derived from) UAccelByteWarsGameInstance."));
	}

	if (!IsRunningDedicatedServer())
	{
		// Begin session right before travel, should be in grace period between DS Begin Session
		UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
		EACPolicy->BeginSession();
	}
	
	IOnlineSubsystem* EOSSub = Online::GetSubsystem(GetWorld(), EOS_SUBSYSTEM);
	IOnlineIdentityPtr EOSIdentity = EOSSub->GetIdentityInterface();
	FString NewUrl = Url;
	if(EOSIdentity->GetUniquePlayerId(0).IsValid())
	{
		FString EOSUserId = EOSIdentity->GetUniquePlayerId(0)->ToString();
		FString AccountId, ProductId;
		EOSUserId.Split(TEXT("|"), &AccountId, &ProductId);
		NewUrl = FString::Printf(TEXT("%s?EOS_PUID=%s"), *Url, *ProductId);
	}

	FTimerHandle TimerHandle;
	GetWorldTimerManager().SetTimer(
		TimerHandle,
		FTimerDelegate::CreateWeakLambda(this, [this, NewUrl, TravelType]()
		{
			ClientTravel(NewUrl, TravelType);
		}),
		3.0f,
		false,
		3.0f);
}

void AAccelByteWarsPlayerController::ClientInstructInstaKillPlayer(const TArray<APlayerState*>& PlayerStates)
{
	ServerInstructInstaKillPlayer(PlayerStates);
}

void AAccelByteWarsPlayerController::ServerInstructInstaKillPlayer_Implementation(const TArray<APlayerState*>& PlayerStates)
{
	AGameModeBase* GameModeBase = GetWorld()->GetAuthGameMode();
	if (!GameModeBase)
	{
		return;
	}

	AAccelByteWarsInGameGameMode* InGameGameMode = Cast<AAccelByteWarsInGameGameMode>(GameModeBase);
	if (!InGameGameMode)
	{
		return;
	}

	InGameGameMode->InstaKillPlayers(PlayerStates);
}

void AAccelByteWarsPlayerController::BeginPlay()
{
	Super::BeginPlay();

	UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
	if(!IsRunningDedicatedServer())
	{
		if(EACPolicy)
		{
			UE_LOG(LogTemp, Log, TEXT("ABTEST: Registering EACPolicy->OnMessageToServer and EACPolicy->OnMessageToPeer"))
			EACPolicy->OnMessageToServer.AddWeakLambda(this, [this](const TArray<uint8>& MessageData){
				OnGotEACMessageFromClient(MessageData);
			});
			EACPolicy->OnMessageToPeer.AddWeakLambda(this, [this](APlayerController* PlayerController, const TArray<uint8>& MessageData)
			{
				OnGotEACMessageFromPeer(MessageData);
			});
		}
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("ABTEST: Registering EACPolicy->OnMessageToClient"))
		EACPolicy->OnMessageToClient.AddWeakLambda(this, [this](APlayerController* PlayerController, const TArray<uint8>& MessageData)
		{
			OnGotEACMessageFromServer(MessageData);
		});
	}
}

void AAccelByteWarsPlayerController::SimulateAdminViolation()
{
	OnSimulateAdminViolation();
	UE_LOG(LogTemp, Log, TEXT("ABTEST: AAccelByteWarsPlayerController::SimulateAdminViolation"))
}

void AAccelByteWarsPlayerController::OnSimulateAdminViolation_Implementation()
{
	UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
	EACPolicy->SimulateAdminViolation();
	UE_LOG(LogTemp, Log, TEXT("ABTEST: AAccelByteWarsPlayerController::OnSimulateAdminViolation_Implementation"))
}

void AAccelByteWarsPlayerController::OnGotEACMessageFromServer_Implementation(const TArray<uint8>& Data)
{
	UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
	if(EACPolicy)
	{
		EACPolicy->ReceiveMessageFromServer(Data);
	}
}

void AAccelByteWarsPlayerController::OnGotEACMessageFromClient_Implementation(const TArray<uint8>& Data)
{
	UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
	if(EACPolicy)
	{
		if(GetPlayerState<APlayerState>() && GetPlayerState<APlayerState>()->GetUniqueId().IsValid())
		{
			EACPolicy->ReceiveMessageFromClient(GetPlayerState<APlayerState>()->GetUniqueId(), Data);
		}
	}
}

void AAccelByteWarsPlayerController::OnGotEACMessageFromPeer_Implementation(const TArray<uint8>& Data)
{
	UAccelByteEACPolicyInstance* EACPolicy = GetGameInstance()->GetSubsystem<UAccelByteEACPolicyInstance>();
	if(EACPolicy)
	{
		if(GetPlayerState<APlayerState>() && GetPlayerState<APlayerState>()->GetUniqueId().IsValid())
		{
			EACPolicy->ReceiveMessageFromPeer(GetPlayerState<APlayerState>()->GetUniqueId(), Data);
		}
	}
}
