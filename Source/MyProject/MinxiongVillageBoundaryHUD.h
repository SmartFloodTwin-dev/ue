#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "MinxiongVillageBoundaryHUD.generated.h"

UCLASS()
class AMinxiongVillageBoundaryHUD : public AHUD
{
    GENERATED_BODY()

public:
    virtual void Tick(float DeltaSeconds) override;
    virtual void DrawHUD() override;

    int32 PickVillage(const FVector2D& MousePosition, int32 PreviousHover) const;
    const TArray<FVector>* GetVillageOutline(int32 VillageIndex) const;
    void SetVillageInteraction(int32 HoveredIndex, int32 SelectedIndex, float SelectedLineWidth);

    float GetDefaultLineWidth() const { return DefaultLineWidth; }
    float GetHoverLineWidth() const { return HoverLineWidth; }

protected:
    virtual void BeginPlay() override;

private:
    using FRing = TArray<FVector2D>;
    using FPolygon = TArray<FRing>;

    struct FVillage
    {
        FText Name;
        FBox2D Bounds = FBox2D(EForceInit::ForceInit);
        TArray<FPolygon> Polygons;
        TSet<int32> OutlineIndices;
        TArray<FVector> Outline;
        int32 LabelIndex = INDEX_NONE;
    };

    struct FBoundarySegment
    {
        int32 Start;
        int32 End;
        int32 Owner;
        int32 Neighbor;

        bool BelongsTo(int32 VillageIndex) const
        {
            return VillageIndex != INDEX_NONE && (Owner == VillageIndex || Neighbor == VillageIndex);
        }
    };

    bool LoadVillageData();
    void SampleBoundaryHeights();
    bool TraceLandscape(const FVector& Start, const FVector& End, FVector& Position) const;
    static bool Contains(const FVillage& Village, const FVector2D& Position);
    void DrawBoundaries(float DPIScale);
    void DrawVillageNames(float DPIScale);

    static constexpr int32 VillageCount = 28;

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries", meta = (ClampMin = "0.1"))
    float DefaultLineWidth = 1.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries", meta = (ClampMin = "0.1"))
    float HoverLineWidth = 2.5f;

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries")
    FLinearColor DefaultColor = FLinearColor(0.12f, 0.12f, 0.12f, 0.25f);

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries")
    FLinearColor HoverColor = FLinearColor(0.95f, 0.97f, 1.0f, 0.70f);

    UPROPERTY(EditDefaultsOnly, Category = "Village Boundaries")
    FLinearColor SelectionColor = FLinearColor(0.95f, 0.97f, 1.0f, 1.0f);

    TArray<FVillage> Villages;
    TArray<FVector> BoundaryPoints;
    TArray<FBoundarySegment> Segments;
    TArray<int32> PendingSamples;
    TArray<int32> RetrySamples;
    FVector2D TerrainCenter = FVector2D::ZeroVector;
    double NextSampleTime = 0.0;
    int32 SampleIndex = 0;
    int32 HoveredVillage = INDEX_NONE;
    int32 SelectedVillage = INDEX_NONE;
    float SelectionLineWidth = 4.0f;
    bool bTerrainSampled = false;
    bool bOutlinesReady = false;
};
