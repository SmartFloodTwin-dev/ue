#include "GeoTIFFReaderActor.h"

#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Async/Async.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/DefaultValueHelper.h"

#include <cmath>

namespace
{
FString ResolveConfiguredDataPath(const FString& Path)
{
#if PLATFORM_LINUX
    if (!Path.IsEmpty() && FPaths::IsRelative(Path))
    {
        return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Path);
    }
#endif

    return Path;
}

bool ParsePredictionTimestamp(
    const FString& DirectoryName,
    int64& OutTimestamp
)
{
    const FString Prefix = TEXT("prediction_");
    if (!DirectoryName.StartsWith(Prefix))
    {
        return false;
    }

    const FString TimestampText =
        DirectoryName.Mid(Prefix.Len(), 15);

    if (TimestampText.Len() != 15 ||
        TimestampText[8] != TEXT('_'))
    {
        return false;
    }

    for (int32 Index = 0; Index < TimestampText.Len(); ++Index)
    {
        if (Index != 8 && !FChar::IsDigit(TimestampText[Index]))
        {
            return false;
        }
    }

    const int32 Year = FCString::Atoi(*TimestampText.Mid(0, 4));
    const int32 Month = FCString::Atoi(*TimestampText.Mid(4, 2));
    const int32 Day = FCString::Atoi(*TimestampText.Mid(6, 2));
    const int32 Hour = FCString::Atoi(*TimestampText.Mid(9, 2));
    const int32 Minute = FCString::Atoi(*TimestampText.Mid(11, 2));
    const int32 Second = FCString::Atoi(*TimestampText.Mid(13, 2));

    if (Year < 1970 || Month < 1 || Month > 12 ||
        Day < 1 || Day > 31 || Hour > 23 ||
        Minute > 59 || Second > 59)
    {
        return false;
    }

    OutTimestamp = Year;
    OutTimestamp = OutTimestamp * 100 + Month;
    OutTimestamp = OutTimestamp * 100 + Day;
    OutTimestamp = OutTimestamp * 100 + Hour;
    OutTimestamp = OutTimestamp * 100 + Minute;
    OutTimestamp = OutTimestamp * 100 + Second;
    return true;
}
}

// ======================================================
// Constructor
// ======================================================


AGeoTIFFReaderActor::AGeoTIFFReaderActor()
#if PLATFORM_LINUX
    : UserPredictionsRoot(TEXT("PINN/outputs/minxiong/user_predictions"))
    , TerrainCSVPath(TEXT("PINN/Minxiong_DEM_Clipped.csv"))
    , PredictionDirectory(TEXT("PINN/outputs/minxiong/prediction"))
#endif
{
    PrimaryActorTick.bCanEverTick = false;

    // 建立地形 Mesh，作為 Actor 根元件
    TerrainMesh = CreateDefaultSubobject<UProceduralMeshComponent>(
        TEXT("TerrainMesh")
    );

    SetRootComponent(TerrainMesh);

    TerrainMesh->SetCollisionEnabled(
        ECollisionEnabled::NoCollision
    );

    // 建立水面 Mesh，附掛在地形根元件
    WaterMesh = CreateDefaultSubobject<UProceduralMeshComponent>(
        TEXT("WaterMesh")
    );

    WaterMesh->SetupAttachment(TerrainMesh);

    WaterMesh->SetCollisionEnabled(
        ECollisionEnabled::NoCollision
    );

    TerrainMaterial = nullptr;
    WaterMaterial = nullptr;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[CSV] Terrain and Water Mesh components created.")
    );
}



// ======================================================
// BeginPlay
// ======================================================

void AGeoTIFFReaderActor::BeginPlay()
{
    Super::BeginPlay();
    AddStatusHUD();

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("========== CSV Flood Animation Started ==========")
    );

    // 1. 載入 DEM CSV
    
    // 1. 載入 DEM CSV
    if (!LoadTerrainCSV())
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[CSV] Failed to load DEM.")
        );

        return;
    }

    // 2. 生成地形 Mesh
    if (bGenerateTerrain)
    {
        GenerateFullTerrainMesh();

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[Terrain] Terrain generation completed.")
        );
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[CSV] DEM loaded successfully.")
    );

    if (!bEnablePredictionAutoSync)
    {
        return;
    }

    bPredictionSyncShuttingDown = false;
    const float PollInterval =
        FMath::Max(0.1f, PredictionPollIntervalSeconds);

    GetWorldTimerManager().SetTimer(
        PredictionPollingTimerHandle,
        this,
        &AGeoTIFFReaderActor::PollLatestPrediction,
        PollInterval,
        true,
        PollInterval
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] Monitoring started: %s (interval %.2f sec)"),
        *ResolveConfiguredDataPath(UserPredictionsRoot),
        PollInterval
    );
}


// ======================================================
// EndPlay
// ======================================================

void AGeoTIFFReaderActor::EndPlay(
    const EEndPlayReason::Type EndPlayReason
)
{
    bPredictionSyncShuttingDown = true;

    if (StatusHUD.IsValid())
    {
        if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
        {
            Viewport->RemoveViewportWidgetContent(StatusHUD.ToSharedRef());
        }
        StatusHUD.Reset();
    }

    GetWorldTimerManager().ClearTimer(
        AnimationTimerHandle
    );

    GetWorldTimerManager().ClearTimer(
        PredictionPollingTimerHandle
    );

    bPredictionScanInProgress = false;
    bPredictionValidationInProgress = false;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[CSV] Animation and prediction polling timers cleared.")
    );

    Super::EndPlay(EndPlayReason);
}

void AGeoTIFFReaderActor::AddStatusHUD()
{
    UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
    if (!Viewport)
    {
        return;
    }

    static const FSlateRoundedBoxBrush Background(
        FLinearColor(0.015f, 0.018f, 0.022f, 0.85f),
        5.0f
    );

    StatusHUD = SNew(SOverlay)
        .Visibility(EVisibility::HitTestInvisible)
        + SOverlay::Slot()
        .HAlign(HAlign_Left)
        .VAlign(VAlign_Bottom)
        .Padding(FMargin(12.0f, 0.0f, 0.0f, 12.0f))
        [
            SNew(SBorder)
            .BorderImage(&Background)
            .Padding(FMargin(8.0f, 2.0f))
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 13))
                .ColorAndOpacity(FLinearColor::White)
                .Justification(ETextJustify::Left)
                .Text_UObject(this, &AGeoTIFFReaderActor::GetStatusHUDText)
            ]
        ];

    Viewport->AddViewportWidgetContent(StatusHUD.ToSharedRef());
}

FText AGeoTIFFReaderActor::GetStatusHUDText() const
{
    if (!bTerrainLoaded)
    {
        return INVTEXT("Status: unavailable");
    }

    if (bPredictionInProgress ||
        bPredictionValidationInProgress ||
        PredictionStablePollCount > 0)
    {
        return INVTEXT("Status: loading...");
    }

    if (GetWorldTimerManager().IsTimerActive(AnimationTimerHandle))
    {
        return FText::FromString(FString::Printf(
            TEXT("Status: playing(%d/%d)"),
            CurrentFrameIndex + 1,
            TotalFrameCount
        ));
    }

    return INVTEXT("Status: ready");
}


// ======================================================
// Load Terrain CSV
// ======================================================

bool AGeoTIFFReaderActor::LoadTerrainCSV()
{
    UE_LOG(
        LogTemp,
        Warning,
        TEXT("========== Loading DEM CSV ==========")
    );

    bTerrainLoaded = false;

    TerrainData.Empty();
    TerrainValidMask.Empty();

    TerrainWidth = 741;
    TerrainHeight = 480;

    const FString CSVPath = ResolveConfiguredDataPath(TerrainCSVPath);

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Path: %s"),
        *CSVPath
    );

    if (!FPaths::FileExists(CSVPath))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[DEM CSV] File not found.")
        );

        return false;
    }

    // 讀取 CSV 文字
    FString FileContent;

    if (!FFileHelper::LoadFileToString(
        FileContent,
        *CSVPath
    ))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[DEM CSV] Failed to read file.")
        );

        return false;
    }

    // 將 CSV 分割成資料列
    TArray<FString> Lines;

    FileContent.ParseIntoArrayLines(
        Lines,
        true
    );

    if (Lines.Num() <= 1)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[DEM CSV] CSV is empty.")
        );

        return false;
    }

    const int32 TotalPixels =
        TerrainWidth * TerrainHeight;

    TerrainData.Init(
        0.0f,
        TotalPixels
    );

    TerrainValidMask.Init(
        0,
        TotalPixels
    );

    double Sum = 0.0;

    float MinElevation =
        TNumericLimits<float>::Max();

    float MaxElevation =
        TNumericLimits<float>::Lowest();

    int32 ValidCount = 0;

    // 跳過第一列標題
    for (int32 LineIndex = 1;
         LineIndex < Lines.Num();
         ++LineIndex)
    {
        TArray<FString> Fields;

        Lines[LineIndex].ParseIntoArray(
            Fields,
            TEXT(","),
            false
        );

        if (Fields.Num() < 6)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[DEM CSV] Invalid row: %d"),
                LineIndex
            );

            TerrainData.Empty();
            TerrainValidMask.Empty();

            return false;
        }

        const int32 Row =
            FCString::Atoi(*Fields[0]);

        const int32 Col =
            FCString::Atoi(*Fields[1]);

        const float Elevation =
            FCString::Atof(*Fields[4]);

        const int32 Valid =
            FCString::Atoi(*Fields[5]);

        if (Row < 0 || Row >= TerrainHeight ||
            Col < 0 || Col >= TerrainWidth)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[DEM CSV] Invalid grid index. Row=%d Col=%d"),
                Row,
                Col
            );

            TerrainData.Empty();
            TerrainValidMask.Empty();

            return false;
        }

        if (Valid != 1 || !std::isfinite(Elevation))
        {
            continue;
        }

        const int32 Index =
            Row * TerrainWidth + Col;

        TerrainData[Index] = Elevation;
        TerrainValidMask[Index] = 1;

        MinElevation = FMath::Min(
            MinElevation,
            Elevation
        );

        MaxElevation = FMath::Max(
            MaxElevation,
            Elevation
        );

        Sum += Elevation;

        ++ValidCount;
    }

    if (ValidCount != 212239)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[DEM CSV] Unexpected valid pixel count: %d / %d"),
            ValidCount,
            TotalPixels
        );

        TerrainData.Empty();
        TerrainValidMask.Empty();

        return false;
    }

    bTerrainLoaded = true;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Size: %d x %d"),
        TerrainWidth,
        TerrainHeight
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Valid Pixels: %d"),
        ValidCount
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Min: %.3f m"),
        MinElevation
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Max: %.3f m"),
        MaxElevation
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[DEM CSV] Mean: %.3f m"),
        Sum / ValidCount
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("========== DEM CSV Loaded ==========")
    );

    return true;
}


// ======================================================
// Load Water CSV
// ======================================================

bool AGeoTIFFReaderActor::LoadWaterCSV(
    const FString& FilePath
)
{
    UE_LOG(
        LogTemp,
        Warning,
        TEXT("========== Loading PINN CSV ==========")
    );

    bRasterLoaded = false;

    RasterData.Empty();
    RasterValidMask.Empty();

    RasterWidth = 741;
    RasterHeight = 480;

    ValidPixelCount = 0;

    MinDepth = TNumericLimits<float>::Max();
    MaxDepth = TNumericLimits<float>::Lowest();

    MeanDepth = 0.0f;

    CurrentFrameTimeSeconds = 0.0f;

    if (!FPaths::FileExists(FilePath))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN CSV] File not found: %s"),
            *FilePath
        );

        return false;
    }

    FString FileContent;

    if (!FFileHelper::LoadFileToString(
        FileContent,
        *FilePath
    ))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN CSV] Failed to read file.")
        );

        return false;
    }

    TArray<FString> Lines;

    FileContent.ParseIntoArrayLines(
        Lines,
        true
    );

    if (Lines.Num() <= 1)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN CSV] CSV is empty.")
        );

        return false;
    }

    const int32 TotalPixels =
        RasterWidth * RasterHeight;

    RasterData.Init(
        0.0f,
        TotalPixels
    );

    RasterValidMask.Init(
        0,
        TotalPixels
    );

    double Sum = 0.0;

    int32 ValidCount = 0;

    // CSV 欄位：
    // 0 time_s
    // 1 row
    // 2 col
    // 3 x_m
    // 4 y_m
    // 5 depth_m
    // 6 u_m_s
    // 7 v_m_s
    // 8 speed_m_s

    for (int32 LineIndex = 1;
         LineIndex < Lines.Num();
         ++LineIndex)
    {
        TArray<FString> Fields;

        Lines[LineIndex].ParseIntoArray(
            Fields,
            TEXT(","),
            false
        );

        if (Fields.Num() < 9)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN CSV] Invalid row: %d"),
                LineIndex
            );

            RasterData.Empty();
            RasterValidMask.Empty();

            return false;
        }

        const float TimeSeconds =
            FCString::Atof(*Fields[0]);

        const int32 Row =
            FCString::Atoi(*Fields[1]);

        const int32 Col =
            FCString::Atoi(*Fields[2]);

        const double WorldX =
            FCString::Atod(*Fields[3]);

        const double WorldY =
            FCString::Atod(*Fields[4]);

        const float Depth =
            FCString::Atof(*Fields[5]);

        if (Row < 0 || Row >= RasterHeight ||
            Col < 0 || Col >= RasterWidth)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN CSV] Invalid grid index. Row=%d Col=%d"),
                Row,
                Col
            );

            RasterData.Empty();
            RasterValidMask.Empty();

            return false;
        }

        if (!std::isfinite(Depth) ||
            !std::isfinite(WorldX) ||
            !std::isfinite(WorldY) ||
            Depth < 0.0f)
        {
            continue;
        }

        // 檢查 CSV 座標是否與網格索引吻合
        const double ExpectedX =
            WaterOriginX + (Col + 0.5) * WaterPixelSizeX;

        const double ExpectedY =
            WaterOriginY + (Row + 0.5) * WaterPixelSizeY;

        if (FMath::Abs(WorldX - ExpectedX) > 0.01 ||
            FMath::Abs(WorldY - ExpectedY) > 0.01)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN CSV] Coordinate mismatch at Row=%d Col=%d"),
                Row,
                Col
            );

            RasterData.Empty();
            RasterValidMask.Empty();

            return false;
        }

        const int32 Index =
            Row * RasterWidth + Col;

        if (RasterValidMask[Index] == 1)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN CSV] Duplicate grid cell. Row=%d Col=%d"),
                Row,
                Col
            );

            RasterData.Empty();
            RasterValidMask.Empty();

            return false;
        }

        RasterData[Index] = Depth;
        RasterValidMask[Index] = 1;

        if (ValidCount == 0)
        {
            CurrentFrameTimeSeconds = TimeSeconds;
        }

        MinDepth = FMath::Min(
            MinDepth,
            Depth
        );

        MaxDepth = FMath::Max(
            MaxDepth,
            Depth
        );

        Sum += Depth;

        ++ValidCount;
    }

    if (ValidCount == 0)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN CSV] No valid pixels found.")
        );

        RasterData.Empty();
        RasterValidMask.Empty();

        return false;
    }

    ValidPixelCount = ValidCount;

    MeanDepth =
        static_cast<float>(Sum / ValidCount);

    bRasterLoaded = true;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] File: %s"),
        *FilePath
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Raster Size: %d x %d"),
        RasterWidth,
        RasterHeight
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Valid Pixels: %d"),
        ValidPixelCount
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Time: %.2f seconds"),
        CurrentFrameTimeSeconds
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Min Depth: %.6f m"),
        MinDepth
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Max Depth: %.6f m"),
        MaxDepth
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN CSV] Mean Depth: %.6f m"),
        MeanDepth
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("========== PINN CSV Loaded ==========")
    );

    return true;
}


// ======================================================
// Sample Terrain Bilinear
// ======================================================

bool AGeoTIFFReaderActor::SampleTerrainBilinear(
    double WorldX,
    double WorldY,
    float& OutElevation
) const
{
    if (!bTerrainLoaded ||
        TerrainData.IsEmpty() ||
        TerrainValidMask.IsEmpty())
    {
        return false;
    }

    // 地理座標轉 DEM 像素中心索引
    const double PixelX =
        (WorldX - TerrainOriginX) /
        TerrainPixelSizeX - 0.5;

    const double PixelY =
        (WorldY - TerrainOriginY) /
        TerrainPixelSizeY - 0.5;

    const int32 X0 =
        static_cast<int32>(std::floor(PixelX));

    const int32 Y0 =
        static_cast<int32>(std::floor(PixelY));

    const int32 X1 = X0 + 1;
    const int32 Y1 = Y0 + 1;

    if (X0 < 0 || Y0 < 0 ||
        X1 >= TerrainWidth ||
        Y1 >= TerrainHeight)
    {
        return false;
    }

    const double FX = PixelX - X0;
    const double FY = PixelY - Y0;

    auto GetElevation =
        [this](int32 X, int32 Y, float& Value) -> bool
    {
        const int32 Index =
            Y * TerrainWidth + X;

        if (!TerrainData.IsValidIndex(Index) ||
            !TerrainValidMask.IsValidIndex(Index))
        {
            return false;
        }

        if (TerrainValidMask[Index] != 1)
        {
            return false;
        }

        Value = TerrainData[Index];

        return std::isfinite(Value);
    };

    float Z00 = 0.0f;
    float Z10 = 0.0f;
    float Z01 = 0.0f;
    float Z11 = 0.0f;

    if (!GetElevation(X0, Y0, Z00) ||
        !GetElevation(X1, Y0, Z10) ||
        !GetElevation(X0, Y1, Z01) ||
        !GetElevation(X1, Y1, Z11))
    {
        return false;
    }

    // 雙線性內插
    const double Z =
        Z00 * (1.0 - FX) * (1.0 - FY) +
        Z10 * FX * (1.0 - FY) +
        Z01 * (1.0 - FX) * FY +
        Z11 * FX * FY;

    OutElevation = static_cast<float>(Z);

    return true;
}


// ======================================================
// Raster Pixel To Local UE
// ======================================================


bool AGeoTIFFReaderActor::RasterCoordinateToLocalUE(
    double WorldX,
    double WorldY,
    double Elevation,
    FVector& OutPosition
) const
{
    const double LocalX =
        (WorldX - CoordinateOriginX) * 100.0;

    const double LocalY =
        (WorldY - CoordinateOriginY) * 100.0;

    const double LocalZ =
        Elevation * TerrainVerticalScale;

    OutPosition = FVector(
        LocalX,
        LocalY,
        LocalZ
    );

    return true;
}



// ======================================================
// Clear Water Mesh
// ======================================================

void AGeoTIFFReaderActor::ClearWaterMesh()
{
    for (int32 Index = 0;
         Index < WaterMeshChunks.Num();
         ++Index)
    {
        UProceduralMeshComponent* Mesh =
            WaterMeshChunks[Index].Get();

        if (!IsValid(Mesh))
        {
            continue;
        }

        Mesh->ClearAllMeshSections();

        if (Mesh != WaterMesh)
        {
            Mesh->DestroyComponent();
        }
    }

    WaterMeshChunks.Reset();

    if (IsValid(WaterMesh))
    {
        WaterMesh->ClearAllMeshSections();
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Mesh] Previous water mesh cleared.")
    );
}




void AGeoTIFFReaderActor::ClearTerrainMesh()
{
    for (int32 Index = 0;
         Index < TerrainMeshChunks.Num();
         ++Index)
    {
        UProceduralMeshComponent* Mesh =
            TerrainMeshChunks[Index].Get();

        if (!IsValid(Mesh))
        {
            continue;
        }

        Mesh->ClearAllMeshSections();

        if (Mesh != TerrainMesh)
        {
            Mesh->DestroyComponent();
        }
    }

    TerrainMeshChunks.Reset();

    if (IsValid(TerrainMesh))
    {
        TerrainMesh->ClearAllMeshSections();
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Terrain] Previous terrain mesh cleared.")
    );
}




void AGeoTIFFReaderActor::GenerateFullTerrainMesh()
{
    if (!bTerrainLoaded || !IsValid(TerrainMesh))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Terrain] DEM is not loaded.")
        );

        return;
    }

    ClearTerrainMesh();

    const int32 ChunkSize =
        FMath::Max(2, TerrainChunkSize);

    int32 GeneratedChunkCount = 0;

    for (int32 Row = 0;
         Row < TerrainHeight - 1;
         Row += ChunkSize)
    {
        for (int32 Col = 0;
             Col < TerrainWidth - 1;
             Col += ChunkSize)
        {
            const int32 RegionWidth =
                FMath::Min(
                    ChunkSize + 1,
                    TerrainWidth - Col
                );

            const int32 RegionHeight =
                FMath::Min(
                    ChunkSize + 1,
                    TerrainHeight - Row
                );

            GenerateTerrainMesh(
                Col,
                Row,
                RegionWidth,
                RegionHeight
            );

            ++GeneratedChunkCount;
        }
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Terrain] Generated %d chunks."),
        GeneratedChunkCount
    );
}




void AGeoTIFFReaderActor::GenerateTerrainMesh(
    int32 StartCol,
    int32 StartRow,
    int32 RegionWidth,
    int32 RegionHeight
)
{
    if (!bTerrainLoaded || !IsValid(TerrainMesh))
    {
        return;
    }

    if (RegionWidth < 2 ||
        RegionHeight < 2 ||
        StartCol < 0 ||
        StartRow < 0 ||
        StartCol + RegionWidth > TerrainWidth ||
        StartRow + RegionHeight > TerrainHeight)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Terrain] Invalid mesh region.")
        );

        return;
    }

    TArray<FVector> Vertices;
    TArray<int32> Triangles;

    TArray<int32> PixelToVertex;

    PixelToVertex.Init(
        INDEX_NONE,
        RegionWidth * RegionHeight
    );

    // 1. 建立地形頂點
    for (int32 Row = 0;
         Row < RegionHeight;
         ++Row)
    {
        for (int32 Col = 0;
             Col < RegionWidth;
             ++Col)
        {
            const int32 RasterCol =
                StartCol + Col;

            const int32 RasterRow =
                StartRow + Row;

            const int32 TerrainIndex =
                RasterRow * TerrainWidth + RasterCol;

            if (!TerrainData.IsValidIndex(TerrainIndex) ||
                !TerrainValidMask.IsValidIndex(TerrainIndex))
            {
                continue;
            }

            if (TerrainValidMask[TerrainIndex] != 1)
            {
                continue;
            }

            const double WorldX =
                TerrainOriginX +
                (RasterCol + 0.5) * TerrainPixelSizeX;

            const double WorldY =
                TerrainOriginY +
                (RasterRow + 0.5) * TerrainPixelSizeY;

            const double Elevation =
                TerrainData[TerrainIndex];

            FVector LocalPosition;

            RasterCoordinateToLocalUE(
                WorldX,
                WorldY,
                Elevation,
                LocalPosition
            );

            const int32 VertexIndex =
                Vertices.Add(LocalPosition);

            const int32 LocalIndex =
                Row * RegionWidth + Col;

            PixelToVertex[LocalIndex] =
                VertexIndex;
        }
    }

    // 2. 建立地形三角形
    for (int32 Row = 0;
         Row < RegionHeight - 1;
         ++Row)
    {
        for (int32 Col = 0;
             Col < RegionWidth - 1;
             ++Col)
        {
            const int32 TL =
                PixelToVertex[
                    Row * RegionWidth + Col
                ];

            const int32 TR =
                PixelToVertex[
                    Row * RegionWidth + Col + 1
                ];

            const int32 BL =
                PixelToVertex[
                    (Row + 1) * RegionWidth + Col
                ];

            const int32 BR =
                PixelToVertex[
                    (Row + 1) * RegionWidth + Col + 1
                ];

            if (TL == INDEX_NONE ||
                TR == INDEX_NONE ||
                BL == INDEX_NONE ||
                BR == INDEX_NONE)
            {
                continue;
            }

            // 第一個三角形
            Triangles.Add(TL);
            Triangles.Add(BL);
            Triangles.Add(TR);

            // 第二個三角形
            Triangles.Add(TR);
            Triangles.Add(BL);
            Triangles.Add(BR);
        }
    }

    if (Vertices.Num() == 0 ||
        Triangles.Num() == 0)
    {
        return;
    }

    // 3. 建立 Mesh Component
    const int32 ChunkIndex =
        TerrainMeshChunks.Num();

    UProceduralMeshComponent* ChunkMesh = nullptr;

    if (ChunkIndex == 0)
    {
        ChunkMesh = TerrainMesh;
    }
    else
    {
        const FName ComponentName(
            *FString::Printf(
                TEXT("TerrainMesh_Chunk_%03d"),
                ChunkIndex
            )
        );

        ChunkMesh =
            NewObject<UProceduralMeshComponent>(
                this,
                ComponentName
            );

        if (!IsValid(ChunkMesh))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[Terrain] Failed to create chunk.")
            );

            return;
        }

        AddInstanceComponent(ChunkMesh);

        ChunkMesh->SetupAttachment(
            GetRootComponent()
        );

        ChunkMesh->SetCollisionEnabled(
            ECollisionEnabled::NoCollision
        );

        ChunkMesh->RegisterComponent();
    }

    // 4. 建立 Mesh Section
    ChunkMesh->CreateMeshSection(
        0,
        Vertices,
        Triangles,
        TArray<FVector>(),
        TArray<FVector2D>(),
        TArray<FColor>(),
        TArray<FProcMeshTangent>(),
        false
    );

    if (TerrainMaterial)
    {
        ChunkMesh->SetMaterial(
            0,
            TerrainMaterial.Get()
        );
    }

    TerrainMeshChunks.Add(ChunkMesh);

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Terrain] Chunk %d: Vertices=%d Triangles=%d"),
        ChunkIndex,
        Vertices.Num(),
        Triangles.Num() / 3
    );
}


// ======================================================
// Generate Full Water Mesh
// ======================================================

void AGeoTIFFReaderActor::GenerateFullWaterMesh()
{
    if (!bRasterLoaded ||
        !bTerrainLoaded ||
        !IsValid(WaterMesh))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Mesh] Raster, DEM or WaterMesh unavailable.")
        );

        return;
    }

    const int32 ChunkSize = 100;

    int32 GeneratedChunkCount = 0;

    // 每個區塊額外包含一列/欄邊界頂點，
    // 避免區塊交界處缺少三角形。
    for (int32 Row = 0;
         Row < RasterHeight - 1;
         Row += ChunkSize)
    {
        for (int32 Col = 0;
             Col < RasterWidth - 1;
             Col += ChunkSize)
        {
            const int32 RegionWidth =
                FMath::Min(
                    ChunkSize + 1,
                    RasterWidth - Col
                );

            const int32 RegionHeight =
                FMath::Min(
                    ChunkSize + 1,
                    RasterHeight - Row
                );

            GenerateWaterMesh(
                Col,
                Row,
                RegionWidth,
                RegionHeight
            );

            ++GeneratedChunkCount;
        }
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Mesh] Full water mesh generated. Chunks=%d"),
        GeneratedChunkCount
    );
}


// ======================================================
// Load And Generate Frame
// ======================================================

void AGeoTIFFReaderActor::LoadAndGenerateFrame(
    int32 FrameIndex
)
{
    if (FrameIndex < 0 ||
        FrameIndex >= TotalFrameCount)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Animation] Invalid frame index: %d"),
            FrameIndex
        );

        return;
    }

    if (!bTerrainLoaded)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Animation] DEM is not loaded.")
        );

        return;
    }

    // CSV 檔名 frame_000.csv、frame_001.csv ...
    const FString CSVPath =
        FPaths::Combine(
            ResolveConfiguredDataPath(PredictionDirectory),
            FString::Printf(
                TEXT("frame_%03d.csv"),
                FrameIndex
            )
        );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Animation] Loading frame %03d: %s"),
        FrameIndex,
        *CSVPath
    );

    if (!LoadWaterCSV(CSVPath))
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Animation] Failed to load frame %03d."),
            FrameIndex
        );

        return;
    }

    ClearWaterMesh();
    GenerateFullWaterMesh();

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Animation] Frame %03d completed. Time=%.2f sec ValidPixels=%d MaxDepth=%.6f m"),
        FrameIndex,
        CurrentFrameTimeSeconds,
        ValidPixelCount,
        MaxDepth
    );
}


// ======================================================
// Advance To Next Frame
// ======================================================

void AGeoTIFFReaderActor::AdvanceToNextFrame()
{
    const int32 NextFrameIndex =
        CurrentFrameIndex + 1;

    if (NextFrameIndex >= TotalFrameCount)
    {
        GetWorldTimerManager().ClearTimer(
            AnimationTimerHandle
        );

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[Animation] Animation completed.")
        );

        return;
    }

    CurrentFrameIndex = NextFrameIndex;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Animation] Advancing to frame %03d."),
        CurrentFrameIndex
    );

    LoadAndGenerateFrame(CurrentFrameIndex);
}


// ======================================================
// Generate Water Mesh
// ======================================================

void AGeoTIFFReaderActor::GenerateWaterMesh(
    int32 StartCol,
    int32 StartRow,
    int32 RegionWidth,
    int32 RegionHeight
)
{
    if (!bRasterLoaded ||
        !bTerrainLoaded ||
        !IsValid(WaterMesh))
    {
        return;
    }

    if (RegionWidth < 2 ||
        RegionHeight < 2 ||
        StartCol < 0 ||
        StartRow < 0 ||
        StartCol + RegionWidth > RasterWidth ||
        StartRow + RegionHeight > RasterHeight)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Mesh] Invalid region.")
        );

        return;
    }

    // 首末列像元中心的平均位置，所有分塊共用完整水面網格的中線。
    const double WaterCenterLocalY =
        (WaterOriginY - CoordinateOriginY +
         RasterHeight * 0.5 * WaterPixelSizeY) * 100.0;

    TArray<FVector> Vertices;
    TArray<int32> Triangles;

    TArray<int32> PixelToVertex;

    PixelToVertex.Init(
        INDEX_NONE,
        RegionWidth * RegionHeight
    );

    int32 ValidVertexCount = 0;

    // ------------------------------------------
    // 1. Generate vertices
    // ------------------------------------------

    for (int32 Row = 0;
         Row < RegionHeight;
         ++Row)
    {
        for (int32 Col = 0;
             Col < RegionWidth;
             ++Col)
        {
            const int32 RasterCol =
                StartCol + Col;

            const int32 RasterRow =
                StartRow + Row;

            const int32 WaterIndex =
                RasterRow * RasterWidth + RasterCol;

            if (!RasterData.IsValidIndex(WaterIndex) ||
                !RasterValidMask.IsValidIndex(WaterIndex))
            {
                continue;
            }

            if (RasterValidMask[WaterIndex] != 1)
            {
                continue;
            }

            const float WaterDepth =
                RasterData[WaterIndex];

            // 沒有實際淹水就不生成水面
            if (!std::isfinite(WaterDepth) ||
                WaterDepth <= 0.001f)
            {
                continue;
            }

            // 取得 TWD97 像素中心座標
            const double WorldX =
                WaterOriginX +
                (RasterCol + 0.5) * WaterPixelSizeX;

            const double WorldY =
                WaterOriginY +
                (RasterRow + 0.5) * WaterPixelSizeY;

            // 從 DEM CSV 取得地形高程
            float TerrainElevation = 0.0f;

            if (!SampleTerrainBilinear(
                WorldX,
                WorldY,
                TerrainElevation
            ))
            {
                continue;
            }

            // 轉換成 UE 座標
            // 地形高程 + 水深
            const double WaterSurfaceElevation =
                TerrainElevation + WaterDepth;

            // 使用共用 TWD97 原點轉換座標
            FVector LocalPosition;

            RasterCoordinateToLocalUE(
                WorldX,
                WorldY,
                WaterSurfaceElevation,
                LocalPosition
            );

            if (bMirrorWaterY)
            {
                LocalPosition.Y = 2.0 * WaterCenterLocalY - LocalPosition.Y;
            }

            const int32 VertexIndex =
                Vertices.Add(LocalPosition);

            const int32 LocalPixelIndex =
                Row * RegionWidth + Col;

            PixelToVertex[LocalPixelIndex] =
                VertexIndex;

            ++ValidVertexCount;
        }
    }

    // ------------------------------------------
    // 2. Generate triangles
    // ------------------------------------------

    int32 TriangleCount = 0;

    // UE 的正面使用順時針繞序；依格距方向決定鏡射後是否交換頂點。
    const bool bReverseWinding =
        bMirrorWaterY && WaterPixelSizeX * WaterPixelSizeY > 0.0;

    for (int32 Row = 0;
         Row < RegionHeight - 1;
         ++Row)
    {
        for (int32 Col = 0;
             Col < RegionWidth - 1;
             ++Col)
        {
            const int32 TL =
                PixelToVertex[
                    Row * RegionWidth + Col
                ];

            const int32 TR =
                PixelToVertex[
                    Row * RegionWidth + Col + 1
                ];

            const int32 BL =
                PixelToVertex[
                    (Row + 1) * RegionWidth + Col
                ];

            const int32 BR =
                PixelToVertex[
                    (Row + 1) * RegionWidth + Col + 1
                ];

            if (TL == INDEX_NONE ||
                TR == INDEX_NONE ||
                BL == INDEX_NONE ||
                BR == INDEX_NONE)
            {
                continue;
            }

            const int32 FirstDiagonalVertex = bReverseWinding ? TR : BL;
            const int32 SecondDiagonalVertex = bReverseWinding ? BL : TR;

            Triangles.Add(TL);
            Triangles.Add(FirstDiagonalVertex);
            Triangles.Add(SecondDiagonalVertex);

            Triangles.Add(SecondDiagonalVertex);
            Triangles.Add(FirstDiagonalVertex);
            Triangles.Add(BR);

            TriangleCount += 2;
        }
    }

    if (Vertices.Num() == 0 ||
        Triangles.Num() == 0)
    {
        return;
    }

    // ------------------------------------------
    // 3. Create Mesh Component
    // ------------------------------------------

    const int32 ChunkIndex =
        WaterMeshChunks.Num();

    UProceduralMeshComponent* ChunkMesh = nullptr;

    if (ChunkIndex == 0)
    {
        ChunkMesh = WaterMesh;
    }
    else
    {
        const FName ComponentName(
            *FString::Printf(
                TEXT("WaterMesh_Chunk_%03d"),
                ChunkIndex
            )
        );

        ChunkMesh =
            NewObject<UProceduralMeshComponent>(
                this,
                ComponentName
            );

        if (!IsValid(ChunkMesh))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[Mesh] Failed to create component.")
            );

            return;
        }

        AddInstanceComponent(ChunkMesh);

        ChunkMesh->SetupAttachment(
            GetRootComponent()
        );

        ChunkMesh->SetCollisionEnabled(
            ECollisionEnabled::NoCollision
        );

        ChunkMesh->RegisterComponent();
    }

    // 建立 Mesh Section
    ChunkMesh->CreateMeshSection(
        0,
        Vertices,
        Triangles,
        TArray<FVector>(),
        TArray<FVector2D>(),
        TArray<FColor>(),
        TArray<FProcMeshTangent>(),
        false
    );

    if (WaterMaterial)
    {
        ChunkMesh->SetMaterial(
            0,
            WaterMaterial.Get()
        );
    }

    WaterMeshChunks.Add(ChunkMesh);

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Mesh] Chunk %d created. Vertices=%d Triangles=%d"),
        ChunkIndex,
        ValidVertexCount,
        TriangleCount
    );
}


// ======================================================
// Generate Water Mesh Test
// ======================================================

void AGeoTIFFReaderActor::GenerateWaterMeshTest()
{
    if (!bRasterLoaded || !bTerrainLoaded)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[Mesh Test] Required data missing.")
        );

        return;
    }

    const int32 CenterCol = 370;
    const int32 CenterRow = 239;

    const int32 PatchWidth = 40;
    const int32 PatchHeight = 40;

    const int32 StartCol =
        CenterCol - PatchWidth / 2;

    const int32 StartRow =
        CenterRow - PatchHeight / 2;

    ClearWaterMesh();

    GenerateWaterMesh(
        StartCol,
        StartRow,
        PatchWidth,
        PatchHeight
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[Mesh Test] Test patch generated.")
    );
}


// ======================================================
// Tick
// ======================================================

void AGeoTIFFReaderActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
}


void AGeoTIFFReaderActor::PollLatestPrediction()
{
    if (bPredictionSyncShuttingDown ||
        !bEnablePredictionAutoSync ||
        bPredictionInProgress ||
        bPredictionScanInProgress ||
        bPredictionValidationInProgress)
    {
        return;
    }

    const FString RootDirectory = ResolveConfiguredDataPath(UserPredictionsRoot);

    UE_LOG(
        LogTemp,
        Log,
        TEXT("[PINN Sync] Scanning prediction directory: %s"),
        *RootDirectory
    );

    bPredictionScanInProgress = true;

    const TWeakObjectPtr<AGeoTIFFReaderActor> WeakThis(this);

    Async(
        EAsyncExecution::ThreadPool,
        [WeakThis, RootDirectory]()
        {
            FString Directory;
            FString FrameSignature;
            FString ErrorMessage;
            TArray<FString> FrameFiles;

            const bool bFound =
                AGeoTIFFReaderActor::FindLatestPredictionDirectory(
                    RootDirectory,
                    Directory,
                    FrameFiles,
                    FrameSignature,
                    ErrorMessage
                );

            AsyncTask(
                ENamedThreads::GameThread,
                [WeakThis,
                 bFound,
                 Directory = MoveTemp(Directory),
                 FrameFiles = MoveTemp(FrameFiles),
                 FrameSignature = MoveTemp(FrameSignature),
                 ErrorMessage = MoveTemp(ErrorMessage)]() mutable
                {
                    if (!WeakThis.IsValid())
                    {
                        return;
                    }

                    AGeoTIFFReaderActor* Actor = WeakThis.Get();
                    if (Actor->bPredictionSyncShuttingDown)
                    {
                        return;
                    }

                    Actor->bPredictionScanInProgress = false;
                    Actor->HandlePredictionScanResult(
                        bFound,
                        Directory,
                        FrameFiles,
                        FrameSignature,
                        ErrorMessage
                    );
                }
            );
        }
    );
}


void AGeoTIFFReaderActor::HandlePredictionScanResult(
    bool bFound,
    const FString& Directory,
    const TArray<FString>& FrameFiles,
    const FString& FrameSignature,
    const FString& ErrorMessage
)
{
    if (!bFound)
    {
        PendingPredictionDirectory.Empty();
        LastPredictionFrameSignature.Empty();
        PredictionStablePollCount = 0;

        if (!ErrorMessage.IsEmpty())
        {
            if (ErrorMessage.StartsWith(TEXT("No prediction_*")))
            {
                UE_LOG(
                    LogTemp,
                    Verbose,
                    TEXT("[PINN Sync] Waiting for CSV completion: %s"),
                    *ErrorMessage
                );
            }
            else
            {
                UE_LOG(
                    LogTemp,
                    Warning,
                    TEXT("[PINN Sync] Error: %s"),
                    *ErrorMessage
                );
            }
        }

        return;
    }

    if (Directory.Equals(
        LastLoadedPredictionDirectory,
        ESearchCase::IgnoreCase
    ))
    {
        PendingPredictionDirectory.Empty();
        LastPredictionFrameSignature.Empty();
        PredictionStablePollCount = 0;
        return;
    }

    if (!Directory.Equals(
        PendingPredictionDirectory,
        ESearchCase::IgnoreCase
    ))
    {
        PendingPredictionDirectory = Directory;
        LastPredictionFrameSignature = FrameSignature;
        PredictionStablePollCount = 1;

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN Sync] New prediction detected: %s"),
            *Directory
        );
    }
    else if (FrameSignature == LastPredictionFrameSignature)
    {
        ++PredictionStablePollCount;
    }
    else
    {
        LastPredictionFrameSignature = FrameSignature;
        PredictionStablePollCount = 1;
    }

    if (PredictionStablePollCount < 3)
    {
        UE_LOG(
            LogTemp,
            Log,
            TEXT("[PINN Sync] Waiting for CSV completion (%d/3 stable checks)."),
            PredictionStablePollCount
        );

        return;
    }

    if (bPredictionValidationInProgress)
    {
        return;
    }

    bPredictionValidationInProgress = true;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] Prediction files stable: %s"),
        *Directory
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] Validating CSV files.")
    );

    const FString RootDirectory = ResolveConfiguredDataPath(UserPredictionsRoot);
    const FString CandidateDirectory = Directory;
    const FString CandidateSignature = FrameSignature;
    const TArray<FString> CandidateFrameFiles = FrameFiles;
    const int32 GridWidth = TerrainWidth;
    const int32 GridHeight = TerrainHeight;
    const double PixelOriginX = WaterOriginX;
    const double PixelOriginY = WaterOriginY;
    const double PixelSizeX = WaterPixelSizeX;
    const double PixelSizeY = WaterPixelSizeY;
    const TWeakObjectPtr<AGeoTIFFReaderActor> WeakThis(this);

    Async(
        EAsyncExecution::ThreadPool,
        [WeakThis,
         RootDirectory,
         CandidateDirectory,
         CandidateSignature,
         CandidateFrameFiles,
         GridWidth,
         GridHeight,
         PixelOriginX,
         PixelOriginY,
         PixelSizeX,
         PixelSizeY]()
        {
            FString Error;
            bool bValid =
                AGeoTIFFReaderActor::ValidatePredictionFrames(
                    CandidateFrameFiles,
                    GridWidth,
                    GridHeight,
                    PixelOriginX,
                    PixelOriginY,
                    PixelSizeX,
                    PixelSizeY,
                    Error
                );

            if (bValid)
            {
                FString LatestDirectory;
                FString LatestSignature;
                FString ScanError;
                TArray<FString> LatestFrameFiles;

                if (!AGeoTIFFReaderActor::FindLatestPredictionDirectory(
                    RootDirectory,
                    LatestDirectory,
                    LatestFrameFiles,
                    LatestSignature,
                    ScanError
                ) ||
                    !LatestDirectory.Equals(
                        CandidateDirectory,
                        ESearchCase::IgnoreCase
                    ) ||
                    LatestSignature != CandidateSignature)
                {
                    bValid = false;
                    Error = TEXT("Prediction changed or was superseded during validation.");
                }
            }

            AsyncTask(
                ENamedThreads::GameThread,
                [WeakThis,
                 CandidateDirectory,
                 CandidateSignature,
                 CandidateFrameFiles,
                 bValid,
                 Error = MoveTemp(Error)]() mutable
                {
                    if (!WeakThis.IsValid())
                    {
                        return;
                    }

                    AGeoTIFFReaderActor* Actor = WeakThis.Get();
                    if (Actor->bPredictionSyncShuttingDown)
                    {
                        return;
                    }

                    Actor->bPredictionValidationInProgress = false;
                    Actor->HandlePredictionValidationResult(
                        CandidateDirectory,
                        CandidateSignature,
                        CandidateFrameFiles,
                        bValid,
                        Error
                    );
                }
            );
        }
    );
}


void AGeoTIFFReaderActor::HandlePredictionValidationResult(
    const FString& Directory,
    const FString& FrameSignature,
    const TArray<FString>& FrameFiles,
    bool bIsValid,
    const FString& ErrorMessage
)
{
    if (!Directory.Equals(
            PendingPredictionDirectory,
            ESearchCase::IgnoreCase
        ) ||
        FrameSignature != LastPredictionFrameSignature)
    {
        return;
    }

    if (bPredictionInProgress)
    {
        PredictionStablePollCount = 0;
        return;
    }

    if (!bIsValid)
    {
        PredictionStablePollCount = 0;

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN Sync] Error: CSV validation failed for %s: %s"),
            *Directory,
            *ErrorMessage
        );

        return;
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] CSV validation passed: %s"),
        *Directory
    );

    const FString PreviousDirectory = PredictionDirectory;
    const int32 PreviousFrameCount = TotalFrameCount;
    const int32 PreviousFrameIndex = CurrentFrameIndex;
    const FString PreviousStatus = PredictionStatus;
    const bool bWasAnimationActive =
        GetWorldTimerManager().IsTimerActive(AnimationTimerHandle);

    if (!LoadPredictionFiles(FrameFiles))
    {
        PredictionStablePollCount = 0;

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN Sync] Error: failed to load validated frame list for %s."),
            *Directory
        );

        return;
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] Loading new prediction: %s"),
        *Directory
    );

    CurrentFrameIndex = 0;

    if (bAutoPlayNewPrediction)
    {
        StartFloodAnimation();
    }
    else
    {
        GetWorldTimerManager().ClearTimer(AnimationTimerHandle);
        LoadAndGenerateFrame(CurrentFrameIndex);
    }

    if (!bRasterLoaded)
    {
        GetWorldTimerManager().ClearTimer(AnimationTimerHandle);
        PredictionDirectory = PreviousDirectory;
        TotalFrameCount = PreviousFrameCount;
        CurrentFrameIndex = PreviousFrameIndex;
        PredictionStatus = PreviousStatus;

        const FString PreviousFramePath = FPaths::Combine(
            ResolveConfiguredDataPath(PreviousDirectory),
            FString::Printf(
                TEXT("frame_%03d.csv"),
                PreviousFrameIndex
            )
        );

        if (FPaths::FileExists(PreviousFramePath))
        {
            LoadWaterCSV(PreviousFramePath);
        }

        if (bWasAnimationActive && PreviousFrameCount > 1)
        {
            GetWorldTimerManager().SetTimer(
                AnimationTimerHandle,
                this,
                &AGeoTIFFReaderActor::AdvanceToNextFrame,
                FMath::Max(0.1f, FrameIntervalSeconds),
                true
            );
        }

        PredictionStablePollCount = 0;

        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN Sync] Error: first frame could not be loaded; previous water mesh was preserved.")
        );

        return;
    }

    LastLoadedPredictionDirectory = Directory;
    PendingPredictionDirectory.Empty();
    LastPredictionFrameSignature.Empty();
    PredictionStablePollCount = 0;

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN Sync] Prediction loaded successfully: %s (%d frames)."),
        *Directory,
        TotalFrameCount
    );

    if (bAutoPlayNewPrediction && TotalFrameCount > 1)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN Sync] Animation started.")
        );
    }
}


bool AGeoTIFFReaderActor::FindLatestPredictionDirectory(
    const FString& RootDirectory,
    FString& OutDirectory,
    TArray<FString>& OutFrameFiles,
    FString& OutFrameSignature,
    FString& OutError
)
{
    OutDirectory.Empty();
    OutFrameFiles.Reset();
    OutFrameSignature.Empty();
    OutError.Empty();

    const FString AbsoluteRoot =
        FPaths::ConvertRelativePathToFull(RootDirectory);
    const FFileStatData RootStat =
        IFileManager::Get().GetStatData(*AbsoluteRoot);

    if (!RootStat.bIsValid || !RootStat.bIsDirectory)
    {
        OutError = FString::Printf(
            TEXT("Prediction root does not exist: %s"),
            *AbsoluteRoot
        );

        return false;
    }

    TArray<FString> CandidateDirectories;
    IFileManager::Get().IterateDirectory(
        *AbsoluteRoot,
        [&CandidateDirectories](const TCHAR* Entry, bool bIsDirectory)
        {
            if (!bIsDirectory)
            {
                return true;
            }

            const FString DirectoryName =
                FPaths::GetCleanFilename(Entry);

            if (DirectoryName.StartsWith(TEXT("prediction_")))
            {
                CandidateDirectories.Add(
                    FPaths::ConvertRelativePathToFull(Entry)
                );
            }

            return true;
        }
    );

    bool bHasBestCandidate = false;
    bool bBestHasTimestamp = false;
    int64 BestTimestamp = 0;
    int64 BestModificationTicks = 0;
    FString BestDirectory;
    FString BestSignature;
    TArray<FString> BestFrameFiles;

    for (const FString& CandidateDirectory : CandidateDirectories)
    {
        TArray<FString> CandidateFrameFiles;
        FString CandidateSignature;
        FString CandidateError;
        int64 CandidateModificationTicks = 0;

        if (!BuildPredictionFrameSignature(
            CandidateDirectory,
            CandidateFrameFiles,
            CandidateSignature,
            CandidateModificationTicks,
            CandidateError
        ))
        {
            continue;
        }

        const FString DirectoryName =
            FPaths::GetCleanFilename(CandidateDirectory);
        int64 CandidateTimestamp = 0;
        const bool bCandidateHasTimestamp =
            ParsePredictionTimestamp(
                DirectoryName,
                CandidateTimestamp
            );

        const bool bIsNewer =
            !bHasBestCandidate ||
            (bCandidateHasTimestamp && !bBestHasTimestamp) ||
            (bCandidateHasTimestamp == bBestHasTimestamp &&
                bCandidateHasTimestamp &&
                (CandidateTimestamp > BestTimestamp ||
                    (CandidateTimestamp == BestTimestamp &&
                        CandidateModificationTicks > BestModificationTicks))) ||
            (!bCandidateHasTimestamp && !bBestHasTimestamp &&
                CandidateModificationTicks > BestModificationTicks);

        if (bIsNewer)
        {
            bHasBestCandidate = true;
            bBestHasTimestamp = bCandidateHasTimestamp;
            BestTimestamp = CandidateTimestamp;
            BestModificationTicks = CandidateModificationTicks;
            BestDirectory = CandidateDirectory;
            BestSignature = CandidateSignature;
            BestFrameFiles = MoveTemp(CandidateFrameFiles);
        }
    }

    if (!bHasBestCandidate)
    {
        OutError = FString::Printf(
            TEXT("No prediction_* directory with frame CSV files found under %s."),
            *AbsoluteRoot
        );

        return false;
    }

    OutDirectory = MoveTemp(BestDirectory);
    OutFrameFiles = MoveTemp(BestFrameFiles);
    OutFrameSignature = MoveTemp(BestSignature);
    return true;
}


bool AGeoTIFFReaderActor::BuildPredictionFrameSignature(
    const FString& Directory,
    TArray<FString>& OutFrameFiles,
    FString& OutFrameSignature,
    int64& OutLatestModificationTicks,
    FString& OutError
)
{
    OutFrameFiles.Reset();
    OutFrameSignature.Empty();
    OutLatestModificationTicks = 0;
    OutError.Empty();

    const FString AbsoluteDirectory =
        FPaths::ConvertRelativePathToFull(Directory);

    IFileManager::Get().IterateDirectory(
        *AbsoluteDirectory,
        [&OutFrameFiles](const TCHAR* Entry, bool bIsDirectory)
        {
            if (bIsDirectory)
            {
                return true;
            }

            const FString FileName =
                FPaths::GetCleanFilename(Entry);
            if (FPaths::GetBaseFilename(FileName).StartsWith(TEXT("frame_")) &&
                FPaths::GetExtension(FileName).Equals(
                    TEXT("csv"),
                    ESearchCase::IgnoreCase
                ))
            {
                OutFrameFiles.Add(
                    FPaths::ConvertRelativePathToFull(Entry)
                );
            }

            return true;
        }
    );

    OutFrameFiles.Sort();
    if (OutFrameFiles.IsEmpty())
    {
        OutError = TEXT("No frame CSV files found.");
        return false;
    }

    const FFileStatData DirectoryStat =
        IFileManager::Get().GetStatData(*AbsoluteDirectory);
    if (!DirectoryStat.bIsValid || !DirectoryStat.bIsDirectory)
    {
        OutError = FString::Printf(
            TEXT("Prediction directory is unavailable: %s"),
            *AbsoluteDirectory
        );

        return false;
    }

    OutLatestModificationTicks =
        DirectoryStat.ModificationTime.GetTicks();

    OutFrameSignature = FString::Printf(
        TEXT("count=%d;"),
        OutFrameFiles.Num()
    );

    for (const FString& FrameFile : OutFrameFiles)
    {
        const FFileStatData FileStat =
            IFileManager::Get().GetStatData(*FrameFile);

        if (!FileStat.bIsValid ||
            FileStat.bIsDirectory ||
            FileStat.FileSize < 0)
        {
            OutError = FString::Printf(
                TEXT("Unable to stat frame CSV: %s"),
                *FrameFile
            );

            return false;
        }

        const int64 ModificationTicks =
            FileStat.ModificationTime.GetTicks();
        OutLatestModificationTicks = FMath::Max(
            OutLatestModificationTicks,
            ModificationTicks
        );

        OutFrameSignature += FString::Printf(
            TEXT("%s|%lld|%lld;"),
            *FPaths::GetCleanFilename(FrameFile),
            static_cast<long long>(FileStat.FileSize),
            static_cast<long long>(ModificationTicks)
        );
    }

    return true;
}


bool AGeoTIFFReaderActor::ValidatePredictionFrames(
    const TArray<FString>& FrameFiles,
    int32 GridWidth,
    int32 GridHeight,
    double PixelOriginX,
    double PixelOriginY,
    double PixelSizeX,
    double PixelSizeY,
    FString& OutError
)
{
    OutError.Empty();

    if (FrameFiles.IsEmpty() || GridWidth <= 0 || GridHeight <= 0)
    {
        OutError = TEXT("Frame list or raster dimensions are invalid.");
        return false;
    }

    static const TCHAR* ExpectedHeaders[] =
    {
        TEXT("time_s"),
        TEXT("row"),
        TEXT("col"),
        TEXT("x_m"),
        TEXT("y_m"),
        TEXT("depth_m"),
        TEXT("u_m_s"),
        TEXT("v_m_s"),
        TEXT("speed_m_s")
    };

    TArray<FString> SortedFrameFiles = FrameFiles;
    SortedFrameFiles.Sort();

    for (int32 FrameIndex = 0;
         FrameIndex < SortedFrameFiles.Num();
         ++FrameIndex)
    {
        const FString& FrameFile = SortedFrameFiles[FrameIndex];
        const FString ExpectedName =
            FString::Printf(TEXT("frame_%03d"), FrameIndex);

        if (FPaths::GetBaseFilename(FrameFile) != ExpectedName ||
            !FPaths::GetExtension(FrameFile).Equals(
                TEXT("csv"),
                ESearchCase::IgnoreCase
            ))
        {
            OutError = FString::Printf(
                TEXT("Frame sequence is not continuous at %s."),
                *ExpectedName
            );

            return false;
        }

        FString FileContent;
        if (!FFileHelper::LoadFileToString(FileContent, *FrameFile) ||
            FileContent.IsEmpty())
        {
            OutError = FString::Printf(
                TEXT("Frame CSV is unreadable or empty: %s"),
                *FrameFile
            );

            return false;
        }

        TArray<FString> Lines;
        FileContent.ParseIntoArrayLines(Lines, true);
        if (Lines.Num() <= 1)
        {
            OutError = FString::Printf(
                TEXT("Frame CSV has no data rows: %s"),
                *FrameFile
            );

            return false;
        }

        TArray<FString> HeaderFields;
        Lines[0].ParseIntoArray(HeaderFields, TEXT(","), false);
        if (HeaderFields.Num() < UE_ARRAY_COUNT(ExpectedHeaders))
        {
            OutError = FString::Printf(
                TEXT("Frame CSV is missing required columns: %s"),
                *FrameFile
            );

            return false;
        }

        for (int32 HeaderIndex = 0;
             HeaderIndex < UE_ARRAY_COUNT(ExpectedHeaders);
             ++HeaderIndex)
        {
            HeaderFields[HeaderIndex].TrimStartAndEndInline();
            if (HeaderIndex == 0 &&
                !HeaderFields[HeaderIndex].IsEmpty() &&
                HeaderFields[HeaderIndex][0] == TCHAR(0xFEFF))
            {
                HeaderFields[HeaderIndex].RemoveAt(
                    0,
                    1,
                    EAllowShrinking::No
                );
            }

            if (!HeaderFields[HeaderIndex].Equals(
                ExpectedHeaders[HeaderIndex],
                ESearchCase::IgnoreCase
            ))
            {
                OutError = FString::Printf(
                    TEXT("Unexpected CSV column %d in %s."),
                    HeaderIndex,
                    *FrameFile
                );

                return false;
            }
        }

        TArray<uint8> ValidCellMask;
        ValidCellMask.Init(0, GridWidth * GridHeight);
        int32 ValidCellCount = 0;

        for (int32 LineIndex = 1;
             LineIndex < Lines.Num();
             ++LineIndex)
        {
            TArray<FString> Fields;
            Lines[LineIndex].ParseIntoArray(Fields, TEXT(","), false);
            if (Fields.Num() < UE_ARRAY_COUNT(ExpectedHeaders))
            {
                OutError = FString::Printf(
                    TEXT("Invalid CSV row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            double TimeSeconds = 0.0;
            int32 Row = 0;
            int32 Col = 0;
            double WorldX = 0.0;
            double WorldY = 0.0;
            double Depth = 0.0;
            double VelocityU = 0.0;
            double VelocityV = 0.0;
            double Speed = 0.0;

            if (!FDefaultValueHelper::ParseDouble(Fields[0], TimeSeconds) ||
                !FDefaultValueHelper::ParseInt(Fields[1], Row) ||
                !FDefaultValueHelper::ParseInt(Fields[2], Col) ||
                !FDefaultValueHelper::ParseDouble(Fields[3], WorldX) ||
                !FDefaultValueHelper::ParseDouble(Fields[4], WorldY) ||
                !FDefaultValueHelper::ParseDouble(Fields[5], Depth) ||
                !FDefaultValueHelper::ParseDouble(Fields[6], VelocityU) ||
                !FDefaultValueHelper::ParseDouble(Fields[7], VelocityV) ||
                !FDefaultValueHelper::ParseDouble(Fields[8], Speed))
            {
                OutError = FString::Printf(
                    TEXT("Non-numeric CSV value at row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            if (Row < 0 || Row >= GridHeight ||
                Col < 0 || Col >= GridWidth)
            {
                OutError = FString::Printf(
                    TEXT("Grid index is out of range at row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            if (!std::isfinite(TimeSeconds) ||
                !std::isfinite(WorldX) ||
                !std::isfinite(WorldY) ||
                !std::isfinite(Depth) ||
                !std::isfinite(VelocityU) ||
                !std::isfinite(VelocityV) ||
                !std::isfinite(Speed))
            {
                OutError = FString::Printf(
                    TEXT("Non-finite CSV value at row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            if (Depth < 0.0)
            {
                continue;
            }

            const double ExpectedX =
                PixelOriginX + (Col + 0.5) * PixelSizeX;
            const double ExpectedY =
                PixelOriginY + (Row + 0.5) * PixelSizeY;

            if (FMath::Abs(WorldX - ExpectedX) > 0.01 ||
                FMath::Abs(WorldY - ExpectedY) > 0.01)
            {
                OutError = FString::Printf(
                    TEXT("Coordinate mismatch at row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            const int32 CellIndex = Row * GridWidth + Col;
            if (ValidCellMask[CellIndex] != 0)
            {
                OutError = FString::Printf(
                    TEXT("Duplicate grid cell at row %d in %s."),
                    LineIndex,
                    *FrameFile
                );

                return false;
            }

            ValidCellMask[CellIndex] = 1;
            ++ValidCellCount;
        }

        if (ValidCellCount == 0)
        {
            OutError = FString::Printf(
                TEXT("Frame CSV contains no valid cells: %s"),
                *FrameFile
            );

            return false;
        }
    }

    return true;
}


// ======================================================
// Start Prediction
// ======================================================


void AGeoTIFFReaderActor::StartPrediction()
{
    // 防止重複送出預測請求
    if (bPredictionInProgress)
    {
        UE_LOG(
            LogTemp,
            Warning,
            TEXT("[PINN API] Prediction is already running.")
        );
        return;
    }

    // 基本參數檢查
    if (RainfallIntensity < 0.0f ||
        RainfallDurationHours <= 0.0f ||
        SimulationHours <= 0.0f ||
        IntervalMinutes <= 0.0f)
    {
        PredictionStatus = TEXT("Invalid input parameters");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Invalid input parameters.")
        );
        return;
    }

    // 建立 JSON Body
    TSharedPtr<FJsonObject> JsonObject =
        MakeShared<FJsonObject>();

    JsonObject->SetNumberField(
        TEXT("rainfall_mm_hr"),
        RainfallIntensity
    );

    JsonObject->SetNumberField(
        TEXT("duration_hr"),
        RainfallDurationHours
    );

    JsonObject->SetNumberField(
        TEXT("simulation_hours"),
        SimulationHours
    );

    JsonObject->SetNumberField(
        TEXT("interval_minutes"),
        IntervalMinutes
    );

    JsonObject->SetStringField(
        TEXT("output_name"),
        FString::Printf(
            TEXT("unreal_%s"),
            *FGuid::NewGuid().ToString(EGuidFormats::Digits)
        )
    );

    // JSON 轉字串
    FString RequestBody;

    TSharedRef<TJsonWriter<>> Writer =
        TJsonWriterFactory<>::Create(&RequestBody);

    if (!FJsonSerializer::Serialize(JsonObject.ToSharedRef(), Writer))
    {
        PredictionStatus = TEXT("JSON serialization failed");
        return;
    }

    // 建立非同步 HTTP POST
    TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request =
        FHttpModule::Get().CreateRequest();

    Request->SetURL(PredictionAPIURL);
    Request->SetVerb(TEXT("POST"));

    Request->SetHeader(
        TEXT("Content-Type"),
        TEXT("application/json")
    );

    Request->SetContentAsString(RequestBody);

    // 更新狀態
    bPredictionInProgress = true;
    PredictionStatus = TEXT("Sending prediction request...");

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Sending request: %s"),
        *RequestBody
    );

    // 註冊非同步回應函式
    Request->OnProcessRequestComplete().BindUObject(
        this,
        &AGeoTIFFReaderActor::OnPredictionResponse
    );

    if (!Request->ProcessRequest())
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Failed to start HTTP request");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Failed to start HTTP request.")
        );
    }
}



void AGeoTIFFReaderActor::OnPredictionResponse(
    FHttpRequestPtr Request,
    FHttpResponsePtr Response,
    bool bWasSuccessful
)
{
    // 1. HTTP 連線檢查
    if (!bWasSuccessful || !Response.IsValid())
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("HTTP connection failed");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] HTTP connection failed.")
        );

        return;
    }

    const int32 StatusCode = Response->GetResponseCode();
    const FString ResponseBody = Response->GetContentAsString();

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] HTTP Status: %d"),
        StatusCode
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Response: %s"),
        *ResponseBody
    );

    // 2. 解析 JSON
    TSharedPtr<FJsonObject> JsonObject;

    TSharedRef<TJsonReader<>> Reader =
        TJsonReaderFactory<>::Create(ResponseBody);

    if (!FJsonSerializer::Deserialize(Reader, JsonObject) ||
        !JsonObject.IsValid())
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Invalid JSON response");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Failed to parse JSON response.")
        );

        return;
    }

    // 3. HTTP 狀態碼檢查
    if (StatusCode < 200 || StatusCode >= 300)
    {
        bPredictionInProgress = false;

        FString ErrorMessage;

        if (JsonObject->TryGetStringField(
            TEXT("message"),
            ErrorMessage
        ))
        {
            PredictionStatus = ErrorMessage;
        }
        else
        {
            PredictionStatus = FString::Printf(
                TEXT("HTTP Error: %d"),
                StatusCode
            );
        }

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Request failed: %s"),
            *PredictionStatus
        );

        return;
    }

    // 4. 確認 PINN 預測完成
    FString APIStatus;

    if (!JsonObject->TryGetStringField(
        TEXT("status"),
        APIStatus
    ) ||
        APIStatus != TEXT("complete"))
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Prediction did not complete");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Prediction did not complete.")
        );

        return;
    }

    // 5. 取得 output_directory
    FString OutputDirectory;

    if (!JsonObject->TryGetStringField(
        TEXT("output_directory"),
        OutputDirectory
    ) ||
        OutputDirectory.IsEmpty())
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Missing output directory");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Missing output_directory.")
        );

        return;
    }

    // 6. 取得 files.csv
    const TSharedPtr<FJsonObject>* FilesObject = nullptr;

    if (!JsonObject->TryGetObjectField(
        TEXT("files"),
        FilesObject
    ) ||
        FilesObject == nullptr ||
        !FilesObject->IsValid())
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Missing files object");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Missing files object.")
        );

        return;
    }

    const TArray<TSharedPtr<FJsonValue>>* CSVArray = nullptr;

    if (!(*FilesObject)->TryGetArrayField(
        TEXT("csv"),
        CSVArray
    ) ||
        CSVArray == nullptr)
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Missing CSV file list");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Missing files.csv.")
        );

        return;
    }

    // 7. 將 JSON CSV 清單轉換成 FString 陣列
    TArray<FString> CSVFiles;

    for (const TSharedPtr<FJsonValue>& Value : *CSVArray)
    {
        if (!Value.IsValid())
        {
            continue;
        }

        FString FilePath;

        if (Value->TryGetString(FilePath))
        {
            CSVFiles.Add(FilePath);
        }
    }

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] CSV files received: %d"),
        CSVFiles.Num()
    );

    // 8. 更新預測資料夾與影格數量
    if (!LoadPredictionFiles(CSVFiles))
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Failed to load prediction file list");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Failed to load prediction files.")
        );

        return;
    }

    // 確認 API 回傳的資料夾與檔案清單一致
    const FString ExpectedDirectory =
        FPaths::ConvertRelativePathToFull(OutputDirectory);

    const FString ActualDirectory =
        FPaths::ConvertRelativePathToFull(PredictionDirectory);

    if (!ExpectedDirectory.Equals(
        ActualDirectory,
        ESearchCase::IgnoreCase
    ))
    {
        bPredictionInProgress = false;
        PredictionStatus = TEXT("Prediction directory mismatch");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Output directory mismatch.")
        );

        return;
    }

    // 9. 預測完成，開始載入與播放
    bPredictionInProgress = false;

    PredictionStatus = TEXT("Prediction completed. Loading frames...");

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Prediction completed. Starting flood animation.")
    );

    StartFloodAnimation();
}


// ======================================================
// Load Prediction Files
// ======================================================

bool AGeoTIFFReaderActor::LoadPredictionFiles(
    const TArray<FString>& CSVFiles
)
{
    TArray<FString> FrameFiles;

    // 篩選 frame_*.csv
    for (const FString& FilePath : CSVFiles)
    {
        const FString FileName =
            FPaths::GetBaseFilename(FilePath);

        const FString Extension =
            FPaths::GetExtension(FilePath);

        if (!FileName.StartsWith(TEXT("frame_")) ||
            !Extension.Equals(
                TEXT("csv"),
                ESearchCase::IgnoreCase
            ))
        {
            continue;
        }

        if (!FPaths::FileExists(FilePath))
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN API] CSV file not found: %s"),
                *FilePath
            );

            return false;
        }

        FrameFiles.Add(FilePath);
    }

    if (FrameFiles.Num() == 0)
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] No frame CSV files found.")
        );

        return false;
    }

    // 依檔名排序：frame_000、frame_001、frame_002...
    FrameFiles.Sort();

    // 確認影格編號連續
    for (int32 Index = 0; Index < FrameFiles.Num(); Index++)
    {
        const FString FileName =
            FPaths::GetBaseFilename(FrameFiles[Index]);

        const FString ExpectedName =
            FString::Printf(TEXT("frame_%03d"), Index);

        if (FileName != ExpectedName)
        {
            UE_LOG(
                LogTemp,
                Error,
                TEXT("[PINN API] Invalid frame sequence. Expected %s, got %s"),
                *ExpectedName,
                *FileName
            );

            return false;
        }
    }

    // 取得新預測資料夾
    const FString NewDirectory =
        FPaths::GetPath(FrameFiles[0]);

    if (NewDirectory.IsEmpty())
    {
        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Invalid prediction directory.")
        );

        return false;
    }

#if PLATFORM_LINUX
    PredictionDirectory = FPaths::ConvertRelativePathToFull(NewDirectory);
#else
    PredictionDirectory = NewDirectory;
#endif
    TotalFrameCount = FrameFiles.Num();

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Prediction directory: %s"),
        *PredictionDirectory
    );

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Total frames: %d"),
        TotalFrameCount
    );

    return true;
}


// ======================================================
// Start Flood Animation
// ======================================================

void AGeoTIFFReaderActor::StartFloodAnimation()
{
    // 停止舊動畫
    GetWorldTimerManager().ClearTimer(
        AnimationTimerHandle
    );

    // 從第 0 幀開始
    CurrentFrameIndex = 0;

    // 載入新預測的第一幀
    LoadAndGenerateFrame(CurrentFrameIndex);

    if (!bRasterLoaded)
    {
        PredictionStatus =
            TEXT("Failed to load first prediction frame");

        UE_LOG(
            LogTemp,
            Error,
            TEXT("[PINN API] Failed to load initial frame.")
        );

        return;
    }

    // 只有一幀時不需要啟動 Timer
    if (TotalFrameCount <= 1)
    {
        PredictionStatus =
            TEXT("Prediction loaded successfully");

        return;
    }

    // 檢查播放間隔
    if (FrameIntervalSeconds <= 0.0f)
    {
        FrameIntervalSeconds = 1.0f;
    }

    // 啟動動畫
    GetWorldTimerManager().SetTimer(
        AnimationTimerHandle,
        this,
        &AGeoTIFFReaderActor::AdvanceToNextFrame,
        FrameIntervalSeconds,
        true
    );

    PredictionStatus =
        TEXT("Prediction loaded. Animation playing.");

    UE_LOG(
        LogTemp,
        Warning,
        TEXT("[PINN API] Flood animation started. Frames=%d Interval=%.2f"),
        TotalFrameCount,
        FrameIntervalSeconds
    );
}

