#include "MinxiongGameMode.h"

#include "Components/InputComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Widgets/SViewport.h"

void AMinxiongPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    Super::SetupPlayerInputComponent(PlayerInputComponent);

    // DefaultPawn routes keyboard and gamepad look through separate rate axes.
    PlayerInputComponent->RemoveAxisBinding(TEXT("DefaultPawn_Turn"));
    PlayerInputComponent->RemoveAxisBinding(TEXT("DefaultPawn_LookUp"));
}

void AMinxiongPlayerController::ReceivedPlayer()
{
    Super::ReceivedPlayer();

    if (!GetLocalPlayer())
    {
        return;
    }

    SetShowMouseCursor(true);

    if (UGameViewportClient* GameViewport = GetWorld()->GetGameViewport())
    {
        FInputModeGameAndUI InputMode;
        InputMode.SetWidgetToFocus(GameViewport->GetGameViewportWidget());
        InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        InputMode.SetHideCursorDuringCapture(false);
        SetInputMode(InputMode);

        // GameAndUI enables capture during mouse down when applied.
        GameViewport->SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
    }
}

AMinxiongGameMode::AMinxiongGameMode()
{
    DefaultPawnClass = AMinxiongPawn::StaticClass();
    PlayerControllerClass = AMinxiongPlayerController::StaticClass();
}
