#pragma once

#include "Engine/GameEngine.h"
#include "MinxiongWindowSize.h"
#include "MinxiongWindow.generated.h"

class IConsoleVariable;

UCLASS()
class UMinxiongGameEngine final : public UGameEngine
{
    GENERATED_BODY()

public:
    void Init(IEngineLoop* InEngineLoop) override;
    void Tick(float DeltaSeconds, bool bIdleMode) override;
    void PreExit() override;

private:
    void ConstrainResolutionRequest(IConsoleVariable* Variable);
    void ConstrainGameWindow();

    FIntPoint LastWindowSize = MinxiongWindow::DefaultWindowSize;
    FDelegateHandle ResolutionChangedHandle;
};
