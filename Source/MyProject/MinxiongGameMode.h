#pragma once

#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "MinxiongGameMode.generated.h"

class AMinxiongVillageBoundaryHUD;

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
    void SetupInputComponent() override;
    void PlayerTick(float DeltaTime) override;
    void UpdateCameraManager(float DeltaSeconds) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FMinxiongVillageOverviewReturnTest;
#endif

    struct FCameraPose
    {
        FVector Location = FVector::ZeroVector;
        FRotator Rotation = FRotator::ZeroRotator;
    };

    int32 FindVillageUnderCursor(const AMinxiongVillageBoundaryHUD& BoundaryHUD) const;
    void SelectVillageUnderCursor();
    void CancelVillageSelection();
    bool StartVillageFocus(int32 VillageIndex, float InitialLineWidth, float Duration);
    void StartCameraTransition(APawn& Pawn, const FCameraPose& Start, const FCameraPose& Target, float Duration);
    void TickCameraTransition(float DeltaTime);
    void StopCameraTransition();

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries", meta = (ClampMin = "0.1"))
    float VillageFocusSeconds = 0.8f;

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries", meta = (ClampMin = "1.0"))
    float SelectedVillageLineWidth = 4.0f;

    int32 HoveredVillage = INDEX_NONE;
    int32 SelectedVillage = INDEX_NONE;
    float CurrentSelectedLineWidth = 0.0f;

    TOptional<FCameraPose> OpeningOverview;
    bool bCameraTransitionActive = false;
    FIntPoint FocusViewportSize = FIntPoint::ZeroValue;
    FCameraPose TransitionStart;
    FCameraPose TransitionTarget;
    float FocusInitialLineWidth = 0.0f;
    float TransitionElapsed = 0.0f;
    float TransitionDuration = 0.0f;
};

UCLASS()
class AMinxiongGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AMinxiongGameMode();
};
