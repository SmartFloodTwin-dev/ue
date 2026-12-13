
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProceduralMeshComponent.h"
#include "TimerManager.h"

#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "GeoTIFFReaderActor.generated.h"

class SWidget;

UCLASS()
class MYPROJECT_API AGeoTIFFReaderActor : public AActor
{
    GENERATED_BODY()

public:

    AGeoTIFFReaderActor();

    virtual void Tick(float DeltaTime) override;


    // ==================================================
    // Terrain Mesh
    // ==================================================

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "Terrain Mesh"
    )
    TObjectPtr<UProceduralMeshComponent> TerrainMesh;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "Terrain Mesh"
    )
    TArray<TObjectPtr<UProceduralMeshComponent>> TerrainMeshChunks;

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Terrain Mesh"
    )
    TObjectPtr<UMaterialInterface> TerrainMaterial;


    // ==================================================
    // Water Mesh
    // ==================================================

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "Flood Mesh"
    )
    TObjectPtr<UProceduralMeshComponent> WaterMesh;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "Flood Mesh"
    )
    TArray<TObjectPtr<UProceduralMeshComponent>> WaterMeshChunks;

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Mesh"
    )
    TObjectPtr<UMaterialInterface> WaterMaterial;

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Mesh"
    )
    bool bMirrorWaterY = false;


protected:

    virtual void BeginPlay() override;

    virtual void EndPlay(
        const EEndPlayReason::Type EndPlayReason
    ) override;

private:
    void AddStatusHUD();
    FText GetStatusHUDText() const;
    TSharedPtr<SWidget> StatusHUD;

protected:
    // ==================================================
    // DEM CSV Loading
    // ==================================================

    bool LoadTerrainCSV();

    TArray<float> TerrainData;

    TArray<uint8> TerrainValidMask;

    int32 TerrainWidth = 0;

    int32 TerrainHeight = 0;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "Terrain CSV"
    )
    bool bTerrainLoaded = false;


    // ==================================================
    // Terrain Mesh Generation
    // ==================================================

    void GenerateFullTerrainMesh();

    void GenerateTerrainMesh(
        int32 StartCol,
        int32 StartRow,
        int32 RegionWidth,
        int32 RegionHeight
    );

    void ClearTerrainMesh();


    // ==================================================
    // Water CSV Loading
    // ==================================================

    bool LoadWaterCSV(
        const FString& FilePath
    );

    TArray<float> RasterData;

    TArray<uint8> RasterValidMask;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    int32 RasterWidth = 0;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    int32 RasterHeight = 0;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    int32 ValidPixelCount = 0;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    float MinDepth = 0.0f;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    float MaxDepth = 0.0f;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    float MeanDepth = 0.0f;

    UPROPERTY(
        VisibleAnywhere,
        BlueprintReadOnly,
        Category = "CSV"
    )
    bool bRasterLoaded = false;


    // ==================================================
    // Coordinate System
    // ==================================================

    // 共用 DEM 中心作為 UE XY 原點
    double CoordinateOriginX = 193380.0;

    double CoordinateOriginY = 2603740.0;

    // DEM 外側左上角原點
    double TerrainOriginX = 186100.0;

    double TerrainOriginY = 2609180.0;

    double TerrainPixelSizeX = 20.0;

    double TerrainPixelSizeY = -20.0;

    // PINN 外側左上角原點
    double WaterOriginX = 186100.0;

    double WaterOriginY = 2609180.0;

    double WaterPixelSizeX = 20.0;

    double WaterPixelSizeY = -20.0;


    // 地理座標轉換為 UE Local Position
    bool RasterCoordinateToLocalUE(
        double WorldX,
        double WorldY,
        double Elevation,
        FVector& OutPosition
    ) const;


    // DEM 雙線性插值
    bool SampleTerrainBilinear(
        double WorldX,
        double WorldY,
        float& OutElevation
    ) const;


    // ==================================================
    // Water Mesh Generation
    // ==================================================

    void LoadAndGenerateFrame(
        int32 FrameIndex
    );

    void ClearWaterMesh();

    void GenerateFullWaterMesh();

    void GenerateWaterMesh(
        int32 StartCol,
        int32 StartRow,
        int32 RegionWidth,
        int32 RegionHeight
    );

    void AdvanceToNextFrame();

    void GenerateWaterMeshTest();


    // ==================================================
    // Animation
    // ==================================================

    FTimerHandle AnimationTimerHandle;

    FTimerHandle PredictionPollingTimerHandle;

    int32 CurrentFrameIndex = 0;

    float CurrentFrameTimeSeconds = 0.0f;


public:


    // ==================================================
    // PINN HTTP API
    // ==================================================

    // 降雨強度（mm/hr）
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN API")
    float RainfallIntensity = 40.0f;

    // 降雨持續時間（小時）
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN API")
    float RainfallDurationHours = 1.0f;

    // 模擬時間（小時）
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN API")
    float SimulationHours = 1.0f;

    // 輸出間隔（分鐘）
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN API")
    float IntervalMinutes = 30.0f;

    // API 網址
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN API")
    FString PredictionAPIURL = TEXT("http://127.0.0.1:8765/predict");

    // API 執行狀態
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "PINN API")
    bool bPredictionInProgress = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "PINN API")
    FString PredictionStatus = TEXT("Ready");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN Sync")
    FString UserPredictionsRoot =
        TEXT("C:/Users/jeff2/Desktop/PINN/outputs/minxiong/user_predictions");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN Sync")
    float PredictionPollIntervalSeconds = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN Sync")
    bool bEnablePredictionAutoSync = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PINN Sync")
    bool bAutoPlayNewPrediction = true;

    FString PendingPredictionDirectory;

    FString LastLoadedPredictionDirectory;

    FString LastPredictionFrameSignature;

    int32 PredictionStablePollCount = 0;

    bool bPredictionScanInProgress = false;

    bool bPredictionValidationInProgress = false;

    bool bPredictionSyncShuttingDown = false;

    // Blueprint 按鈕呼叫
    UFUNCTION(BlueprintCallable, Category = "PINN API")
    void StartPrediction();

protected:

    // HTTP 請求完成回呼
    void OnPredictionResponse(
        FHttpRequestPtr Request,
        FHttpResponsePtr Response,
        bool bWasSuccessful
    );

    void PollLatestPrediction();

    void HandlePredictionScanResult(
        bool bFound,
        const FString& Directory,
        const TArray<FString>& FrameFiles,
        const FString& FrameSignature,
        const FString& ErrorMessage
    );

    void HandlePredictionValidationResult(
        const FString& Directory,
        const FString& FrameSignature,
        const TArray<FString>& FrameFiles,
        bool bIsValid,
        const FString& ErrorMessage
    );

    static bool FindLatestPredictionDirectory(
        const FString& RootDirectory,
        FString& OutDirectory,
        TArray<FString>& OutFrameFiles,
        FString& OutFrameSignature,
        FString& OutError
    );

    static bool BuildPredictionFrameSignature(
        const FString& Directory,
        TArray<FString>& OutFrameFiles,
        FString& OutFrameSignature,
        int64& OutLatestModificationTicks,
        FString& OutError
    );

    static bool ValidatePredictionFrames(
        const TArray<FString>& FrameFiles,
        int32 GridWidth,
        int32 GridHeight,
        double PixelOriginX,
        double PixelOriginY,
        double PixelSizeX,
        double PixelSizeY,
        FString& OutError
    );

    // 載入 API 回傳的 CSV 清單
    bool LoadPredictionFiles(const TArray<FString>& CSVFiles);

    // 預測完成後開始播放
    void StartFloodAnimation();


    // ==================================================
    // File Paths
    // ==================================================

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "CSV"
    )
    FString TerrainCSVPath =
        TEXT("C:/Users/jeff2/processing/Minxiong_DEM_Clipped.csv");


    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Animation"
    )
    FString PredictionDirectory =
        TEXT("C:/Users/jeff2/Desktop/PINN/outputs/minxiong/prediction");


    // ==================================================
    // Animation Settings
    // ==================================================

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Animation"
    )
    int32 TotalFrameCount = 4;


    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Animation"
    )
    float FrameIntervalSeconds = 1.0f;


    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Flood Animation"
    )
    bool bAutoPlay = true;


    // ==================================================
    // Terrain Settings
    // ==================================================

    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Terrain Mesh"
    )
    int32 TerrainChunkSize = 100;


    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Terrain Mesh"
    )
    float TerrainVerticalScale = 100.0f;


    UPROPERTY(
        EditAnywhere,
        BlueprintReadWrite,
        Category = "Terrain Mesh"
    )
    bool bGenerateTerrain = true;
};
