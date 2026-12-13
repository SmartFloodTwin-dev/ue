#include "MinxiongGameMode.h"

#include "MinxiongVillageBoundaryHUD.h"
#include "MinxiongWindow.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InputComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PawnMovementComponent.h"
#include "SceneView.h"
#include "UObject/Package.h"
#include "Widgets/SViewport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Math/PerspectiveMatrix.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

namespace
{
constexpr double VillageViewportFraction = 0.80;
constexpr double VillageFocusPitch = -89.9;

// Measured from the complete NewMap Landscape2 streaming proxy grid (world cm).
// The persistent landscape can have no loaded components when the camera initializes.
const FBox2D OverviewTerrainXY(FVector2D(-727136.345, -414911.753), FVector2D(753136.345, 542911.753));
constexpr double OverviewGroundZ = 574.0; // Rounded down from the lowest proxy bounds.
constexpr double OverviewFill = 0.997; // Accommodate integer-pixel window dimensions at the edges.

bool FitLandscapeOverview(const FRotator& Rotation, const FSceneViewProjectionData& Projection, FVector& Location)
{
    const FMatrix& Matrix = Projection.ProjectionMatrix;
    if (!Projection.IsPerspectiveProjection() || Matrix.M[0][0] <= 0.0 || Matrix.M[1][1] <= 0.0)
    {
        return false;
    }

    const FRotationMatrix Basis(Rotation);
    const FVector Forward = Basis.GetUnitAxis(EAxis::X);
    const FVector Right = Basis.GetUnitAxis(EAxis::Y);
    const FVector Up = Basis.GetUnitAxis(EAxis::Z);
    FBox2D UnitFootprint(ForceInit);
    for (double X : {-1.0, 1.0})
    {
        for (double Y : {-1.0, 1.0})
        {
            const FVector Ray = Forward + Right * ((X - Matrix.M[2][0]) / Matrix.M[0][0])
                + Up * ((Y - Matrix.M[2][1]) / Matrix.M[1][1]);
            if (Ray.Z >= -UE_DOUBLE_SMALL_NUMBER)
            {
                return false;
            }
            UnitFootprint += FVector2D(Ray) / -Ray.Z;
        }
    }

    // If each corner ray reaches the lowest ground plane inside the landscape, it also
    // intersects the heightfield above it. Use the largest footprint that fits both axes.
    const FVector2D FootprintSize = UnitFootprint.GetSize();
    const FVector2D TerrainSize = OverviewTerrainXY.GetSize();
    const double Height = FMath::Min(TerrainSize.X / FootprintSize.X, TerrainSize.Y / FootprintSize.Y) * OverviewFill;
    const FVector2D Center = OverviewTerrainXY.GetCenter() - UnitFootprint.GetCenter() * Height;
    Location = FVector(Center.X, Center.Y, OverviewGroundZ + Height);
    return !Location.ContainsNaN();
}

struct FFitAxis
{
    double Scale;
    double ProjectionOffset;
    double MinimumCenterSlope;
    double MaximumCenterSlope;
    double MinimumCenterAtOrigin = -TNumericLimits<double>::Max();
    double MaximumCenterAtOrigin = TNumericLimits<double>::Max();

    FFitAxis(double InScale, double InProjectionOffset, double HalfExtent)
        : Scale(InScale)
        , ProjectionOffset(InProjectionOffset)
        , MinimumCenterSlope((HalfExtent - ProjectionOffset) / Scale)
        , MaximumCenterSlope((HalfExtent + ProjectionOffset) / Scale)
    {
    }

    void Include(double Coordinate, double Depth)
    {
        MinimumCenterAtOrigin = FMath::Max(MinimumCenterAtOrigin, Coordinate - MinimumCenterSlope * Depth);
        MaximumCenterAtOrigin = FMath::Min(MaximumCenterAtOrigin, Coordinate + MaximumCenterSlope * Depth);
    }

    double GetMinimumCameraDistance() const
    {
        // At this distance the two tightest limits on camera position meet.
        return (MinimumCenterAtOrigin - MaximumCenterAtOrigin) / (MinimumCenterSlope + MaximumCenterSlope);
    }

    double FindCenteredCoordinate(const TArray<FVector>& Points, int32 Axis, double Distance) const
    {
        double Low = MinimumCenterAtOrigin - MinimumCenterSlope * Distance;
        double High = MaximumCenterAtOrigin + MaximumCenterSlope * Distance;
        // The other axis may govern zoom. Find the center of this axis's projected extrema
        // at the chosen distance, since the world-space midpoint ignores depth differences.
        for (int32 Iteration = 0; Iteration < 32 && High - Low > 0.01; ++Iteration)
        {
            const double Candidate = (Low + High) * 0.5;
            double MinProjected = TNumericLimits<double>::Max();
            double MaxProjected = -TNumericLimits<double>::Max();
            for (const FVector& Point : Points)
            {
                const double Projected = ProjectionOffset + Scale * (Point[Axis] - Candidate) / (Point.Z + Distance);
                MinProjected = FMath::Min(MinProjected, Projected);
                MaxProjected = FMath::Max(MaxProjected, Projected);
            }
            if (MinProjected + MaxProjected > 0.0)
            {
                Low = Candidate;
            }
            else
            {
                High = Candidate;
            }
        }
        return (Low + High) * 0.5;
    }
};

bool FitVillageCamera(const TArray<FVector>& Outline, const FRotator& Rotation,
    const FSceneViewProjectionData& Projection, double StrokeWidth, FVector& CameraLocation)
{
    const FIntRect& View = Projection.GetConstrainedViewRect();
    if (Outline.IsEmpty() || !Projection.IsPerspectiveProjection() || !Projection.IsValidViewRectangle()
        || Projection.ProjectionMatrix.M[0][0] <= 0.0 || Projection.ProjectionMatrix.M[1][1] <= 0.0)
    {
        return false;
    }

    // In normalized device coordinates, subtracting one full stroke / view dimension
    // leaves half a stroke on either side of the projected centerline.
    const double HalfExtentX = VillageViewportFraction - StrokeWidth / View.Width();
    const double HalfExtentY = VillageViewportFraction - StrokeWidth / View.Height();
    const double OffsetX = Projection.ProjectionMatrix.M[2][0];
    const double OffsetY = Projection.ProjectionMatrix.M[2][1];
    if (HalfExtentX <= FMath::Abs(OffsetX) || HalfExtentY <= FMath::Abs(OffsetY))
    {
        return false;
    }

    FFitAxis X(Projection.ProjectionMatrix.M[0][0], OffsetX, HalfExtentX);
    FFitAxis Y(Projection.ProjectionMatrix.M[1][1], OffsetY, HalfExtentY);
    const FRotationMatrix Basis(Rotation);
    const FVector Forward = Basis.GetUnitAxis(EAxis::X);
    const FVector Right = Basis.GetUnitAxis(EAxis::Y);
    const FVector Up = Basis.GetUnitAxis(EAxis::Z);
    const FVector Origin = Outline[0];
    TArray<FVector> CameraSpacePoints;
    CameraSpacePoints.Reserve(Outline.Num());
    double MinDepth = 0.0;
    for (const FVector& Point : Outline)
    {
        const FVector Relative = Point - Origin;
        const FVector CameraSpace(Relative | Right, Relative | Up, Relative | Forward);
        CameraSpacePoints.Add(CameraSpace);
        X.Include(CameraSpace.X, CameraSpace.Z);
        Y.Include(CameraSpace.Y, CameraSpace.Z);
        MinDepth = FMath::Min(MinDepth, CameraSpace.Z);
    }

    const double NearDepth = FMath::Max(static_cast<double>(Projection.GetNearPlaneFromProjectionMatrix()) + 1.0, 1.0);
    const double Distance = FMath::Max3(X.GetMinimumCameraDistance(), Y.GetMinimumCameraDistance(), NearDepth - MinDepth);
    CameraLocation = Origin - Forward * Distance
        + Right * X.FindCenteredCoordinate(CameraSpacePoints, 0, Distance)
        + Up * Y.FindCenteredCoordinate(CameraSpacePoints, 1, Distance);
    return !CameraLocation.ContainsNaN();
}
}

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

void AMinxiongPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();

    // The game viewport forwards release in NoCapture mode, even when it omits mouse-down.
    // Slate can handle the click first without capturing the mouse for the game.
    InputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this, &AMinxiongPlayerController::SelectVillageUnderCursor);
    InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AMinxiongPlayerController::CancelVillageSelection).bConsumeInput = false;
}

void AMinxiongPlayerController::PlayerTick(float DeltaTime)
{
    Super::PlayerTick(DeltaTime);
    TickCameraTransition(DeltaTime);
}

void AMinxiongPlayerController::UpdateCameraManager(float DeltaSeconds)
{
    Super::UpdateCameraManager(DeltaSeconds);

    APawn* Pawn = GetPawn();
    const ULocalPlayer* LocalPlayer = GetLocalPlayer();
    if (!OpeningOverview.IsSet() && LocalPlayer && PlayerCameraManager && Pawn && Pawn == GetViewTarget())
    {
        // Record the opening composition before later pans or zooms.
        FCameraPose Pose;
        PlayerCameraManager->GetCameraViewPoint(Pose.Location, Pose.Rotation);
        if (!Pose.Location.ContainsNaN() && !Pose.Rotation.ContainsNaN())
        {
            if (UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName()) == TEXT("/Game/NewMap"))
            {
                FMinimalViewInfo View = PlayerCameraManager->GetCameraCacheView();
                const FIntRect ReferenceView(0, 0, MinxiongWindow::AspectWidth, MinxiongWindow::AspectHeight);
                FSceneViewProjectionData Projection;
                Projection.SetViewRectangle(ReferenceView);
                FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(
                    View, LocalPlayer->AspectRatioAxisConstraint, ReferenceView, Projection);

                FVector OverviewLocation;
                if (FitLandscapeOverview(Pose.Rotation, Projection, OverviewLocation))
                {
                    Pawn->SetActorLocation(Pawn->GetActorLocation() + OverviewLocation - Pose.Location,
                        false, nullptr, ETeleportType::TeleportPhysics);
                    Super::UpdateCameraManager(0.0f);
                    PlayerCameraManager->GetCameraViewPoint(Pose.Location, Pose.Rotation);
                }
            }
            OpeningOverview = Pose;
        }
    }

    if (AMinxiongVillageBoundaryHUD* BoundaryHUD = Cast<AMinxiongVillageBoundaryHUD>(GetHUD()))
    {
        // Deproject after the camera cache is updated, including while the pointer is still
        // and camera motion moves a different village underneath it.
        HoveredVillage = FindVillageUnderCursor(*BoundaryHUD);
        BoundaryHUD->SetVillageInteraction(HoveredVillage, SelectedVillage, CurrentSelectedLineWidth);
    }
}

int32 AMinxiongPlayerController::FindVillageUnderCursor(const AMinxiongVillageBoundaryHUD& BoundaryHUD) const
{
    FIntPoint ViewportSize;
    GetViewportSize(ViewportSize.X, ViewportSize.Y);
    FVector2D Mouse;
    if (!GetMousePosition(Mouse.X, Mouse.Y) || Mouse.X < 0.0 || Mouse.Y < 0.0
        || Mouse.X >= ViewportSize.X || Mouse.Y >= ViewportSize.Y
        || BoundaryHUD.GetHitBoxAtCoordinates(Mouse, true))
    {
        return INDEX_NONE;
    }

    return BoundaryHUD.PickVillage(Mouse, HoveredVillage);
}

void AMinxiongPlayerController::SelectVillageUnderCursor()
{
    const AMinxiongVillageBoundaryHUD* BoundaryHUD = Cast<AMinxiongVillageBoundaryHUD>(GetHUD());
    if (!BoundaryHUD)
    {
        return;
    }

    const int32 VillageIndex = FindVillageUnderCursor(*BoundaryHUD);
    if (VillageIndex == INDEX_NONE)
    {
        return;
    }

    if (VillageIndex == SelectedVillage)
    {
        CancelVillageSelection();
        return;
    }

    const float InitialLineWidth = VillageIndex == HoveredVillage ? BoundaryHUD->GetHoverLineWidth() : 0.0f;
    StartVillageFocus(VillageIndex, InitialLineWidth, VillageFocusSeconds);
}

void AMinxiongPlayerController::CancelVillageSelection()
{
    if (SelectedVillage == INDEX_NONE)
    {
        return;
    }

    SelectedVillage = INDEX_NONE;
    CurrentSelectedLineWidth = 0.0f;

    APawn* Pawn = GetPawn();
    if (!OpeningOverview.IsSet() || !Pawn || Pawn != GetViewTarget())
    {
        StopCameraTransition();
        return;
    }

    FCameraPose Start;
    GetPlayerViewPoint(Start.Location, Start.Rotation);
    StartCameraTransition(*Pawn, Start, OpeningOverview.GetValue(), VillageFocusSeconds);
}

bool AMinxiongPlayerController::StartVillageFocus(int32 VillageIndex, float InitialLineWidth, float Duration)
{
    APawn* Pawn = GetPawn();
    const ULocalPlayer* LocalPlayer = GetLocalPlayer();
    const AMinxiongVillageBoundaryHUD* BoundaryHUD = Cast<AMinxiongVillageBoundaryHUD>(GetHUD());
    const TArray<FVector>* Outline = BoundaryHUD ? BoundaryHUD->GetVillageOutline(VillageIndex) : nullptr;
    if (!OpeningOverview.IsSet() || !Pawn || Pawn != GetViewTarget() || !PlayerCameraManager
        || !LocalPlayer || !LocalPlayer->ViewportClient || !Outline)
    {
        return false;
    }

    FViewport* Viewport = LocalPlayer->ViewportClient->Viewport;
    FSceneViewProjectionData Projection;
    if (!LocalPlayer->GetProjectionData(Viewport, Projection))
    {
        return false;
    }

    FCameraPose Start;
    GetPlayerViewPoint(Start.Location, Start.Rotation);
    const double TargetPitch = FMath::Clamp(VillageFocusPitch, static_cast<double>(PlayerCameraManager->ViewPitchMin),
        static_cast<double>(PlayerCameraManager->ViewPitchMax));
    FCameraPose Target;
    Target.Rotation = FRotator(TargetPitch, Start.Rotation.Yaw, 0.0);
    if (!FitVillageCamera(*Outline, Target.Rotation, Projection, SelectedVillageLineWidth, Target.Location))
    {
        return false;
    }

    FocusViewportSize = Viewport->GetSizeXY();
    FocusInitialLineWidth = InitialLineWidth;
    SelectedVillage = VillageIndex;
    CurrentSelectedLineWidth = InitialLineWidth;
    StartCameraTransition(*Pawn, Start, Target, Duration);
    return true;
}

void AMinxiongPlayerController::StartCameraTransition(APawn& Pawn, const FCameraPose& Start,
    const FCameraPose& Target, float Duration)
{
    TransitionStart = Start;
    TransitionTarget = Target;
    TransitionElapsed = 0.0f;
    TransitionDuration = FMath::Max(Duration, 0.1f);

    if (!bCameraTransitionActive)
    {
        SetIgnoreMoveInput(true);
        SetIgnoreLookInput(true);
        Pawn.ConsumeMovementInputVector();
        if (UPawnMovementComponent* Movement = Pawn.GetMovementComponent())
        {
            Movement->StopMovementImmediately();
        }
        bCameraTransitionActive = true;
    }
}

void AMinxiongPlayerController::TickCameraTransition(float DeltaTime)
{
    if (!bCameraTransitionActive)
    {
        return;
    }

    APawn* Pawn = GetPawn();
    if (!Pawn || Pawn != GetViewTarget())
    {
        StopCameraTransition();
        CurrentSelectedLineWidth = SelectedVillage == INDEX_NONE ? 0.0f : SelectedVillageLineWidth;
        return;
    }

    if (SelectedVillage != INDEX_NONE)
    {
        FIntPoint ViewportSize;
        GetViewportSize(ViewportSize.X, ViewportSize.Y);
        if (ViewportSize != FocusViewportSize
            && !StartVillageFocus(SelectedVillage, CurrentSelectedLineWidth, TransitionDuration - TransitionElapsed))
        {
            return;
        }
    }

    TransitionElapsed += DeltaTime;
    const float Time = FMath::Clamp(TransitionElapsed / TransitionDuration, 0.0f, 1.0f);
    const float Ease = Time * Time * (3.0f - 2.0f * Time);
    const FVector CameraLocation = FMath::Lerp(TransitionStart.Location, TransitionTarget.Location, Ease);
    const FVector EyeOffset = Pawn->GetPawnViewLocation() - Pawn->GetActorLocation();
    Pawn->SetActorLocation(CameraLocation - EyeOffset, false, nullptr, ETeleportType::TeleportPhysics);
    SetControlRotation(Time >= 1.0f ? TransitionTarget.Rotation
        : FQuat::Slerp(TransitionStart.Rotation.Quaternion(), TransitionTarget.Rotation.Quaternion(), Ease).Rotator());
    if (SelectedVillage != INDEX_NONE)
    {
        CurrentSelectedLineWidth = FMath::Lerp(FocusInitialLineWidth, SelectedVillageLineWidth, Ease);
    }

    if (Time >= 1.0f)
    {
        StopCameraTransition();
    }
}

void AMinxiongPlayerController::StopCameraTransition()
{
    if (bCameraTransitionActive)
    {
        SetIgnoreMoveInput(false);
        SetIgnoreLookInput(false);
        bCameraTransitionActive = false;
    }
}

AMinxiongGameMode::AMinxiongGameMode()
{
    DefaultPawnClass = AMinxiongPawn::StaticClass();
    PlayerControllerClass = AMinxiongPlayerController::StaticClass();
    HUDClass = AMinxiongVillageBoundaryHUD::StaticClass();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinxiongLandscapeOverviewFitTest, "MyProject.Minxiong.LandscapeOverviewFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMinxiongLandscapeOverviewFitTest::RunTest(const FString& Parameters)
{
    const FRotator Rotation(-89.9, -90.0, 0.0);
    const FMatrix ViewRotation = FInverseRotationMatrix(Rotation) * FMatrix(
        FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
    const FIntPoint Aspect(MinxiongWindow::AspectWidth, MinxiongWindow::AspectHeight);

    FSceneViewProjectionData Projection;
    Projection.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_DOUBLE_PI * 0.25, Aspect.X, Aspect.Y, 10.0);
    FVector Location;
    if (!TestTrue(TEXT("The overview fits from the NewMap opening rotation"), FitLandscapeOverview(Rotation, Projection, Location)))
    {
        return false;
    }

    // Keep the calibrated pose while the viewport size changes, including pixel rounding.
    const FIntPoint Small = Aspect * 30;
    for (const FIntPoint Size : {Small, Aspect * 80, Aspect * 120,
        Small + FIntPoint(1, 0), Small + FIntPoint(0, 1), Small - FIntPoint(1, 0), Small - FIntPoint(0, 1)})
    {
        const FIntRect View(0, 0, Size.X, Size.Y);
        Projection.SetViewRectangle(View);
        Projection.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_DOUBLE_PI * 0.25, Size.X, Size.Y, 10.0);
        Projection.ViewOrigin = Location;
        Projection.ViewRotationMatrix = ViewRotation;
        const FMatrix Inverse = Projection.ComputeViewProjectionMatrix().Inverse();

        FBox2D Footprint(ForceInit);
        for (const FVector2D Screen : {FVector2D(0, 0), FVector2D(Size.X, 0), FVector2D(0, Size.Y), FVector2D(Size)})
        {
            FVector Origin;
            FVector Direction;
            FSceneView::DeprojectScreenToWorld(Screen, View, Inverse, Origin, Direction);
            const FVector2D Hit(Origin + Direction * ((OverviewGroundZ - Origin.Z) / Direction.Z));
            TestTrue(TEXT("Each viewport corner lands on the terrain"), OverviewTerrainXY.IsInside(Hit));
            Footprint += Hit;
        }

        const FVector2D SizeRatio = Footprint.GetSize() / OverviewTerrainXY.GetSize();
        TestTrue(TEXT("The overview uses at least 99% of each terrain axis"), SizeRatio.X > 0.99 && SizeRatio.Y > 0.99);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinxiongVillageCameraFitTest, "MyProject.Minxiong.VillageCameraFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMinxiongVillageCameraFitTest::RunTest(const FString& Parameters)
{
    const TArray<FVector> Outline = {
        {-105000.0, 300.0, 30000.0}, {20000.0, 70000.0, 800.0},
        {140000.0, 300.0, 2500.0}, {4000.0, -33000.0, 7000.0},
        {-2500.0, 5000.0, 48000.0}
    };
    const FRotator Rotation(VillageFocusPitch, -83.0, 0.0);
    constexpr double StrokeWidth = 4.0;

    for (const FIntPoint& Size : {FIntPoint(1920, 1080), FIntPoint(750, 1200)})
    {
        FSceneViewProjectionData Projection;
        Projection.SetViewRectangle(FIntRect(FIntPoint(20, 30), FIntPoint(20, 30) + Size));
        Projection.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_DOUBLE_PI * 0.25, Size.X, Size.Y, 10.0);
        Projection.ProjectionMatrix.M[2][0] = 0.05;
        Projection.ViewRotationMatrix = FInverseRotationMatrix(Rotation) * FMatrix(
            FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
        if (!TestTrue(TEXT("Fit returns a target camera"), FitVillageCamera(Outline, Rotation, Projection, StrokeWidth, Projection.ViewOrigin)))
        {
            return false;
        }

        FBox2D ProjectedBounds(ForceInit);
        for (const FVector& Point : Outline)
        {
            FVector2D ScreenPoint;
            if (!TestTrue(TEXT("The outline point is visible"), FSceneView::ProjectWorldToScreen(Point,
                Projection.GetConstrainedViewRect(), Projection.ComputeViewProjectionMatrix(), ScreenPoint)))
            {
                return false;
            }
            ProjectedBounds += ScreenPoint;
        }

        const FVector2D SizeWithStroke = ProjectedBounds.GetSize() + FVector2D(StrokeWidth, StrokeWidth);
        const double MaxRatio = FMath::Max(SizeWithStroke.X / Size.X, SizeWithStroke.Y / Size.Y);
        const FVector2D Center = FVector2D(Projection.GetConstrainedViewRect().Min) + FVector2D(Size) * 0.5;
        TestTrue(TEXT("The limiting axis uses 80% of the view including stroke"), FMath::IsNearlyEqual(MaxRatio, VillageViewportFraction, 0.0001));
        TestTrue(TEXT("Both axes of the projected outline are centered"), ProjectedBounds.GetCenter().Equals(Center, 0.1));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMinxiongVillageOverviewReturnTest, "MyProject.Minxiong.VillageOverviewReturn",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMinxiongVillageOverviewReturnTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    AMinxiongPlayerController* Controller = World->SpawnActor<AMinxiongPlayerController>();
    const FRotator OpeningRotation(-76.0, 37.0, 0.0);
    AMinxiongPawn* Pawn = World->SpawnActor<AMinxiongPawn>(FVector(12000.0, 36000.0, 90000.0), OpeningRotation);
    if (!TestNotNull(TEXT("Transient controller"), Controller) || !TestNotNull(TEXT("Transient pawn"), Pawn))
    {
        return false;
    }

    Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
    if (!Controller->PlayerCameraManager)
    {
        Controller->SpawnPlayerCameraManager();
    }
    Controller->UpdateCameraManager(0.0f);
    TestFalse(TEXT("Camera update before possession is ignored"), Controller->OpeningOverview.IsSet());
    Controller->Possess(Pawn);
    World->TimeSeconds = 1.0;
    Controller->UpdateCameraManager(0.0f);
    const FVector OpeningLocation = Pawn->GetPawnViewLocation();
    if (!TestTrue(TEXT("The possessed pawn's first camera view is captured"), Controller->OpeningOverview.IsSet()))
    {
        return false;
    }
    TestTrue(TEXT("Opening camera location includes the pawn eye offset"),
        Controller->OpeningOverview->Location.Equals(OpeningLocation, 0.01));

    Pawn->AddActorWorldOffset(FVector(12000.0, -15000.0, 6000.0));
    Controller->SetControlRotation(FRotator(-80.0, 29.0, 0.0));
    Controller->UpdateCameraManager(0.0f);
    AMinxiongPlayerController::FCameraPose Panned;
    Controller->GetPlayerViewPoint(Panned.Location, Panned.Rotation);
    const AMinxiongPlayerController::FCameraPose Focused = {Panned.Location + FVector(5000.0, 10000.0, -40000.0),
        FRotator(-89.9, Panned.Rotation.Yaw, 0.0)};

    Controller->SetIgnoreMoveInput(true);
    Controller->SelectedVillage = 0;
    Controller->StartCameraTransition(*Pawn, Panned, Focused, Controller->VillageFocusSeconds);
    Controller->TickCameraTransition(Controller->VillageFocusSeconds * 0.25f);
    Controller->UpdateCameraManager(0.0f);
    const FVector InterruptedLocation = Pawn->GetPawnViewLocation();
    Controller->CancelVillageSelection();
    TestEqual(TEXT("Cancellation clears selection immediately"), Controller->SelectedVillage, INDEX_NONE);
    TestTrue(TEXT("The return starts from the interrupted view"), Controller->TransitionStart.Location.Equals(InterruptedLocation, 0.01));
    TestTrue(TEXT("The return targets the opening camera after panning"), Controller->TransitionTarget.Location.Equals(OpeningLocation, 0.01));

    Controller->TickCameraTransition(Controller->VillageFocusSeconds * 0.25f);
    const float Elapsed = Controller->TransitionElapsed;
    Controller->CancelVillageSelection();
    TestEqual(TEXT("Cancelling again while no village is selected leaves progress intact"), Controller->TransitionElapsed, Elapsed);
    Controller->TickCameraTransition(Controller->VillageFocusSeconds);
    TestTrue(TEXT("The camera returns to its opening position and rotation"), Pawn->GetPawnViewLocation().Equals(OpeningLocation, 0.01)
        && Controller->GetControlRotation().Equals(OpeningRotation, 0.01));
    TestFalse(TEXT("Completion restores look input"), Controller->IsLookInputIgnored());
    TestTrue(TEXT("An independent move-input ignore scope survives the transition"), Controller->IsMoveInputIgnored());
    Controller->SetIgnoreMoveInput(false);
    TestFalse(TEXT("The transition released its own move-input ignore scope"), Controller->IsMoveInputIgnored());
    return true;
}
#endif
