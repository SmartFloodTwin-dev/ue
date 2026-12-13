#include "MinxiongWindow.h"

#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameUserSettings.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "UnrealEngine.h"
#include "Widgets/SWindow.h"

#if PLATFORM_LINUX
THIRD_PARTY_INCLUDES_START
#include <SDL3/SDL_video.h>
THIRD_PARTY_INCLUDES_END
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
using namespace MinxiongWindow;

FIntPoint GetClientSize(const SWindow& Window)
{
    const FVector2D Size = Window.GetClientSizeInScreen();
    return FIntPoint(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y));
}

#if PLATFORM_LINUX
SDL_Window* GetSdlWindow(const SWindow& Window)
{
    const TSharedPtr<const FGenericWindow> NativeWindow = Window.GetNativeWindow();
    return NativeWindow ? static_cast<SDL_Window*>(NativeWindow->GetOSWindowHandle()) : nullptr;
}
#endif
}

void UMinxiongGameEngine::Init(IEngineLoop* InEngineLoop)
{
    if (FPlatformProperties::SupportsWindowedMode() && FApp::CanEverRender() && FSlateApplication::IsInitialized() &&
        !FSlateApplication::Get().IsRenderingOffScreen())
    {
        LastWindowSize = FitWindowAspect(FIntPoint(GSystemResolution.ResX, GSystemResolution.ResY));
        IConsoleVariable* Resolution = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SetRes"));
        ResolutionChangedHandle = Resolution->OnChangedDelegate().AddUObject(this, &ThisClass::ConstrainResolutionRequest);
    }

    Super::Init(InEngineLoop);

    if (!ResolutionChangedHandle.IsValid())
    {
        return;
    }

#if PLATFORM_LINUX
    if (const TSharedPtr<SWindow> Window = GameViewportWindow.Pin())
    {
        // UE's Linux backend does not forward the aspect-ratio project setting to SDL.
        SDL_Window* SdlWindow = GetSdlWindow(*Window);
        constexpr float Aspect = float(AspectWidth) / AspectHeight;
        if (SdlWindow && !SDL_SetWindowAspectRatio(SdlWindow, Aspect, Aspect))
        {
            UE_LOG(LogTemp, Warning, TEXT("Could not set the game window's native aspect ratio."));
        }
    }
#endif

    ConstrainGameWindow();
    UGameUserSettings* Settings = GetGameUserSettings();
    Settings->SetScreenResolution(LastWindowSize);
    Settings->SetFullscreenMode(EWindowMode::Windowed);
    Settings->ConfirmVideoMode();
}

void UMinxiongGameEngine::Tick(float DeltaSeconds, bool bIdleMode)
{
    if (ResolutionChangedHandle.IsValid())
    {
        ConstrainGameWindow();
    }
    Super::Tick(DeltaSeconds, bIdleMode);
}

void UMinxiongGameEngine::PreExit()
{
    if (ResolutionChangedHandle.IsValid())
    {
        IConsoleManager::Get().FindConsoleVariable(TEXT("r.SetRes"))->OnChangedDelegate().Remove(ResolutionChangedHandle);
        ResolutionChangedHandle.Reset();
    }
    Super::PreExit();
}

void UMinxiongGameEngine::ConstrainResolutionRequest(IConsoleVariable* Variable)
{
    const FString Request = Variable->GetString().TrimStartAndEnd().ToLower();
    FString Width, HeightAndMode;
    if (!Request.Split(TEXT("x"), &Width, &HeightAndMode))
    {
        return;
    }

    const FIntPoint Size(FCString::Atoi(*Width), FCString::Atoi(*HeightAndMode));
    if (Request.EndsWith(TEXT("f")))
    {
        if (const TSharedPtr<SWindow> Window = GameViewportWindow.Pin();
            Window && Window->GetWindowMode() == EWindowMode::Windowed && !Window->IsWindowMaximized())
        {
            const FIntPoint ClientSize = GetClientSize(*Window);
            if (HasWindowAspect(ClientSize))
            {
                LastWindowSize = ClientSize;
            }
        }

        FSystemResolution::RequestResolutionChange(LastWindowSize.X, LastWindowSize.Y, EWindowMode::Windowed);

        // The fullscreen command also updates user settings, even when its resolution request is rejected.
        if (IsInitialized())
        {
            UGameUserSettings* Settings = GetGameUserSettings();
            Settings->SetScreenResolution(LastWindowSize);
            Settings->SetFullscreenMode(EWindowMode::Windowed);
            Settings->ConfirmVideoMode();
        }
    }
    else if (Size.X > 0 && Size.Y > 0 && !HasWindowAspect(Size))
    {
        const FIntPoint Constrained = FitWindowAspect(Size);
        FSystemResolution::RequestResolutionChange(Constrained.X, Constrained.Y, EWindowMode::Windowed);
    }
}

void UMinxiongGameEngine::ConstrainGameWindow()
{
    const TSharedPtr<SWindow> Window = GameViewportWindow.Pin();
    if (!Window || Window->IsWindowMinimized())
    {
        return;
    }

    if (Window->GetWindowMode() != EWindowMode::Windowed)
    {
        Window->SetWindowMode(EWindowMode::Windowed);
        Window->Resize(FVector2D(LastWindowSize));
        return;
    }
#if PLATFORM_LINUX
    if (SDL_Window* SdlWindow = GetSdlWindow(*Window);
        SdlWindow && (SDL_GetWindowFlags(SdlWindow) & SDL_WINDOW_FULLSCREEN))
    {
        // A compositor can switch the native window without updating Unreal's cached window mode.
        SDL_SetWindowFullscreen(SdlWindow, false);
        return;
    }
#endif
    if (Window->IsWindowMaximized())
    {
        Window->Restore();
        return;
    }

    const FIntPoint Size = GetClientSize(*Window);
    if (HasWindowAspect(Size))
    {
        LastWindowSize = Size;
    }
    else if (Size.X > 0 && Size.Y > 0)
    {
        // A desktop compositor can bypass the native drag constraint when tiling a window.
        Window->Resize(FVector2D(FitWindowAspect(Size)));
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinxiongWindowAspectTest, "MyProject.Minxiong.WindowAspect",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMinxiongWindowAspectTest::RunTest(const FString& Parameters)
{
    TestTrue(TEXT("Default size has the calibrated aspect"), HasWindowAspect(DefaultWindowSize));
    TestTrue(TEXT("A one-pixel rounding error is allowed"), HasWindowAspect(FIntPoint(1360, 879)));
    TestFalse(TEXT("A two-pixel height change requires correction"), HasWindowAspect(FIntPoint(1360, 878)));
    TestFalse(TEXT("Minimized dimensions do not count as usable"), HasWindowAspect(FIntPoint::ZeroValue));
    TestEqual(TEXT("Height-limited work area"), FitWindowAspect(FIntPoint(1280, 720)), FIntPoint(1105, 715));
    TestEqual(TEXT("Width-limited work area"), FitWindowAspect(FIntPoint(1000, 880)), FIntPoint(986, 638));
    TestEqual(TEXT("Both minimum dimensions preserve the aspect"), FitWindowAspect(FIntPoint(500, 330)), MinimumWindowSize);
    return true;
}
#endif
