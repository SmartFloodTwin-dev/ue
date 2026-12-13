#pragma once

#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "MinxiongGameMode.generated.h"

UCLASS()
class AMinxiongPawn : public ADefaultPawn
{
    GENERATED_BODY()

protected:
    void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
};

UCLASS()
class AMinxiongPlayerController : public APlayerController
{
    GENERATED_BODY()

protected:
    void ReceivedPlayer() override;
};

UCLASS()
class AMinxiongGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AMinxiongGameMode();
};
