#include "MinxiongWindowSize.h"

#include "Engine/GameEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "UnrealEngine.h"

class FMinxiongWindowStartupModule final : public IModuleInterface
{
    void StartupModule() override
    {
        if (GIsEditor || IsRunningCommandlet() || !FPlatformProperties::SupportsWindowedMode() ||
            !FApp::CanEverRender() || !FSlateApplication::IsInitialized() ||
            FSlateApplication::Get().IsRenderingOffScreen())
        {
            return;
        }

        // The loading screen can create and show the window before the game engine is initialized.
        UGameEngine::EnableGameWindowSettingsOverride(false);

        using namespace MinxiongWindow;
        const FIntPoint SavedSize(GSystemResolution.ResX, GSystemResolution.ResY);
        FIntPoint Limit = GSystemResolution.WindowMode == EWindowMode::Windowed && HasWindowAspect(SavedSize)
            ? SavedSize : DefaultWindowSize;

        const FDisplayMetrics& Metrics = FSlateApplication::Get().GetCachedDisplayMetricsByRef();
        const int32 MonitorIndex = GSystemResolution.MonitorIndex;
        const FPlatformRect& WorkArea = Metrics.MonitorInfo.IsValidIndex(MonitorIndex)
            ? Metrics.MonitorInfo[MonitorIndex].WorkArea : Metrics.PrimaryDisplayWorkAreaRect;
        if (WorkArea.Right > WorkArea.Left && WorkArea.Bottom > WorkArea.Top)
        {
            // Reserve room for native decorations before the window's frame exists.
            Limit = Limit.ComponentMin(FIntPoint(WorkArea.Right - WorkArea.Left - 32,
                WorkArea.Bottom - WorkArea.Top - 64));
        }

        const FIntPoint Size = FitWindowAspect(Limit);
        GSystemResolution.ResX = Size.X;
        GSystemResolution.ResY = Size.Y;
        GSystemResolution.WindowMode = EWindowMode::Windowed;
        FSystemResolution::RequestResolutionChange(Size.X, Size.Y, EWindowMode::Windowed);
    }
};

IMPLEMENT_MODULE(FMinxiongWindowStartupModule, MinxiongWindowStartup)
