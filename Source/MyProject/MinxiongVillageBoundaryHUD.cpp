#include "MinxiongVillageBoundaryHUD.h"

#include "Algo/AnyOf.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "CollisionQueryParams.h"
#include "Dom/JsonObject.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "EngineFontServices.h"
#include "Fonts/FontCache.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GlobalRenderResources.h"
#include "LandscapeProxy.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"

DEFINE_LOG_CATEGORY_STATIC(LogMinxiongVillageBoundary, Log, All);

namespace
{
using FJsonArray = TArray<TSharedPtr<FJsonValue>>;

constexpr double DrapeStep = 2000.0; // Match the Landscape's 20 m elevation spacing.
constexpr double BoundaryLift = 8.0;
constexpr double SharedBoundaryTolerance = 1.0; // Centimeters, including source rounding.
constexpr int32 SamplesPerFrame = 512;

bool ReadPoint(const FJsonArray& Values, int32 Index, FVector2D& Point)
{
    double Easting;
    double Northing;
    if (!Values[Index]->TryGetNumber(Easting) || !Values[Index + 1]->TryGetNumber(Northing) ||
        !FMath::IsFinite(Easting) || !FMath::IsFinite(Northing))
    {
        return false;
    }

    // Landscape2 uses the aligned NewMap DEM origin and runs south along positive Y.
    Point = FVector2D((Easting - 193380.0) * 100.0, (2605020.0 - Northing) * 100.0);
    return true;
}

enum class ERingLocation : uint8 { Outside, Inside, Boundary };

ERingLocation LocateInRing(const TArray<FVector2D>& Ring, const FVector2D& Position)
{
    bool bInside = false;
    for (int32 Index = 1; Index < Ring.Num(); ++Index)
    {
        const FVector2D& A = Ring[Index - 1];
        const FVector2D& B = Ring[Index];
        const FVector2D Delta = B - A;
        const double LengthSquared = Delta.SizeSquared();
        if (LengthSquared > UE_DOUBLE_SMALL_NUMBER)
        {
            const double Along = FMath::Clamp(((Position - A) | Delta) / LengthSquared, 0.0, 1.0);
            if ((Position - (A + Along * Delta)).SizeSquared() <= FMath::Square(SharedBoundaryTolerance))
            {
                return ERingLocation::Boundary;
            }
        }

        if ((A.Y > Position.Y) != (B.Y > Position.Y) &&
            Position.X < A.X + (Position.Y - A.Y) * Delta.X / Delta.Y)
        {
            bInside = !bInside;
        }
    }
    return bInside ? ERingLocation::Inside : ERingLocation::Outside;
}

void AppendStroke(TArray<FCanvasUVTri>& Triangles, const FVector2D& Start, const FVector2D& End,
                  double Width, const FLinearColor& Color)
{
    const FVector2D Normal = (End - Start).GetSafeNormal();
    if (Normal.IsNearlyZero())
    {
        return;
    }

    const FVector2D Side = FVector2D(-Normal.Y, Normal.X) * (Width * 0.5);
    const FVector2D A = Start - Side;
    const FVector2D B = Start + Side;
    const FVector2D C = End + Side;
    const FVector2D D = End - Side;
    FCanvasUVTri First;
    First.V0_Pos = A;
    First.V1_Pos = B;
    First.V2_Pos = C;
    First.V0_Color = First.V1_Color = First.V2_Color = Color;
    Triangles.Add(First);
    First.V1_Pos = C;
    First.V2_Pos = D;
    Triangles.Add(First);
}

FVector2D ClampLabel(const FVector2D& Position, const FVector2D& Size, const FVector2D& Viewport)
{
    constexpr double Padding = 6.0;
    return FVector2D(
        FMath::Clamp(Position.X, Padding, FMath::Max(Padding, Viewport.X - Size.X - Padding)),
        FMath::Clamp(Position.Y, Padding, FMath::Max(Padding, Viewport.Y - Size.Y - Padding)));
}
}

void AMinxiongVillageBoundaryHUD::BeginPlay()
{
    Super::BeginPlay();
    if (!LoadVillageData())
    {
        UE_LOG(LogMinxiongVillageBoundary, Error, TEXT("Could not load Minxiong/VillageBoundaries.json."));
    }
}

bool AMinxiongVillageBoundaryHUD::LoadVillageData()
{
    FString Content;
    TSharedPtr<FJsonObject> Root;
    const FJsonArray* VillageValues;
    const FJsonArray* SegmentValues;
    if (!FFileHelper::LoadFileToString(Content, *(FPaths::ProjectContentDir() / TEXT("Minxiong/VillageBoundaries.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Content), Root) || !Root ||
        !Root->TryGetArrayField(TEXT("villages"), VillageValues) || VillageValues->Num() != VillageCount ||
        !Root->TryGetArrayField(TEXT("segments"), SegmentValues) || SegmentValues->IsEmpty())
    {
        return false;
    }

    TMap<FVector2D, int32> PointIndices;
    const auto AddBoundaryPoint = [this, &PointIndices](const FVector2D& Point)
    {
        if (const int32* Existing = PointIndices.Find(Point))
        {
            return *Existing;
        }
        const int32 Index = BoundaryPoints.Emplace(Point.X, Point.Y, 0.0);
        PointIndices.Add(Point, Index);
        return Index;
    };

    FString PreviousCode;
    FBox2D TerrainBounds(EForceInit::ForceInit);
    for (const TSharedPtr<FJsonValue>& Value : *VillageValues)
    {
        const TSharedPtr<FJsonObject>* VillageObject;
        FString Code;
        FString Name;
        const FJsonArray* Polygons;
        const FJsonArray* Label;
        FVector2D LabelPoint;
        if (!Value->TryGetObject(VillageObject) || !VillageObject->IsValid() ||
            !(*VillageObject)->TryGetStringField(TEXT("code"), Code) || Code.IsEmpty() || Code.Compare(PreviousCode) <= 0 ||
            !(*VillageObject)->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty() ||
            !(*VillageObject)->TryGetArrayField(TEXT("polygons"), Polygons) || Polygons->IsEmpty() ||
            !(*VillageObject)->TryGetArrayField(TEXT("label"), Label) || Label->Num() != 2 || !ReadPoint(*Label, 0, LabelPoint))
        {
            return false;
        }

        PreviousCode = MoveTemp(Code);
        FVillage& Village = Villages.AddDefaulted_GetRef();
        Village.Name = FText::AsCultureInvariant(MoveTemp(Name));
        Village.LabelIndex = AddBoundaryPoint(LabelPoint);
        for (const TSharedPtr<FJsonValue>& PolygonValue : *Polygons)
        {
            const FJsonArray* Rings;
            if (!PolygonValue->TryGetArray(Rings) || Rings->IsEmpty())
            {
                return false;
            }

            FPolygon& Polygon = Village.Polygons.AddDefaulted_GetRef();
            for (const TSharedPtr<FJsonValue>& RingValue : *Rings)
            {
                const FJsonArray* Points;
                if (!RingValue->TryGetArray(Points) || Points->Num() < 4)
                {
                    return false;
                }

                FRing& Ring = Polygon.AddDefaulted_GetRef();
                Ring.Reserve(Points->Num());
                for (const TSharedPtr<FJsonValue>& PointValue : *Points)
                {
                    const FJsonArray* Coordinates;
                    FVector2D Point;
                    if (!PointValue->TryGetArray(Coordinates) || Coordinates->Num() != 2 || !ReadPoint(*Coordinates, 0, Point))
                    {
                        return false;
                    }
                    Ring.Add(Point);
                    Village.Bounds += Point;
                }
                if (Ring[0] != Ring.Last())
                {
                    return false;
                }
            }
        }
        TerrainBounds += Village.Bounds;
    }

    TerrainCenter = TerrainBounds.GetCenter();
    for (const TSharedPtr<FJsonValue>& Value : *SegmentValues)
    {
        const FJsonArray* Fields;
        FVector2D Start;
        FVector2D End;
        int32 Owner;
        int32 Neighbor = INDEX_NONE;
        if (!Value->TryGetArray(Fields) || (Fields->Num() != 5 && Fields->Num() != 6) ||
            !ReadPoint(*Fields, 0, Start) || !ReadPoint(*Fields, 2, End) || Start == End ||
            !(*Fields)[4]->TryGetNumber(Owner) || !Villages.IsValidIndex(Owner) ||
            (Fields->Num() == 6 && (!(*Fields)[5]->TryGetNumber(Neighbor) || !Villages.IsValidIndex(Neighbor) || Neighbor == Owner)))
        {
            return false;
        }

        // Sample along long segments as well as at their original shared endpoints.
        const int32 Steps = FMath::CeilToInt((End - Start).Size() / DrapeStep);
        int32 LastIndex = AddBoundaryPoint(Start);
        for (int32 Step = 1; Step <= Steps; ++Step)
        {
            const FVector2D Point = Step == Steps ? End : FMath::Lerp(Start, End, static_cast<double>(Step) / Steps);
            const int32 Index = AddBoundaryPoint(Point);
            Segments.Add({LastIndex, Index, Owner, Neighbor});
            Villages[Owner].OutlineIndices.Add(LastIndex);
            Villages[Owner].OutlineIndices.Add(Index);
            if (Neighbor != INDEX_NONE)
            {
                Villages[Neighbor].OutlineIndices.Add(LastIndex);
                Villages[Neighbor].OutlineIndices.Add(Index);
            }
            LastIndex = Index;
        }
    }

    PendingSamples.Reserve(BoundaryPoints.Num());
    for (int32 Index = 0; Index < BoundaryPoints.Num(); ++Index)
    {
        PendingSamples.Add(Index);
    }
    return true;
}

void AMinxiongVillageBoundaryHUD::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!PendingSamples.IsEmpty() && GetWorld()->GetTimeSeconds() >= NextSampleTime)
    {
        SampleBoundaryHeights();
    }
}

void AMinxiongVillageBoundaryHUD::SampleBoundaryHeights()
{
    const int32 BatchEnd = FMath::Min(SampleIndex + SamplesPerFrame, PendingSamples.Num());
    for (; SampleIndex < BatchEnd; ++SampleIndex)
    {
        const int32 PointIndex = PendingSamples[SampleIndex];
        FVector& Point = BoundaryPoints[PointIndex];
        const FVector2D XY(Point.X, Point.Y);
        const auto Sample = [this](const FVector2D& Position, FVector& Hit)
        {
            return TraceLandscape(FVector(Position.X, Position.Y, 60000.0), FVector(Position.X, Position.Y, -30000.0), Hit);
        };

        FVector Hit;
        if (Sample(XY, Hit))
        {
            Point.Z = Hit.Z + BoundaryLift;
            bTerrainSampled = true;
            continue;
        }

        // A few outer vertices lie beyond the last Landscape component. Borrow a
        // nearby terrain height while preserving the boundary's original XY.
        const FVector2D Inward = (TerrainCenter - XY).GetSafeNormal();
        if (bTerrainSampled && (Sample(XY + Inward * 750.0, Hit) || Sample(XY + Inward * DrapeStep, Hit)))
        {
            Point.Z = Hit.Z + BoundaryLift;
        }
        else
        {
            RetrySamples.Add(PointIndex);
        }
    }

    if (SampleIndex == PendingSamples.Num())
    {
        if (bTerrainSampled)
        {
            for (FVillage& Village : Villages)
            {
                Village.Outline.Reset(Village.OutlineIndices.Num());
                for (int32 PointIndex : Village.OutlineIndices)
                {
                    Village.Outline.Add(BoundaryPoints[PointIndex]);
                }
            }
            if (!bOutlinesReady)
            {
                UE_LOG(LogMinxiongVillageBoundary, Display, TEXT("Loaded %d villages, %d boundary segments; %d height samples pending."),
                    Villages.Num(), Segments.Num(), RetrySamples.Num());
            }
            bOutlinesReady = true;
        }

        Swap(PendingSamples, RetrySamples);
        RetrySamples.Reset();
        SampleIndex = 0;
        NextSampleTime = GetWorld()->GetTimeSeconds() + 1.0;
    }
}

bool AMinxiongVillageBoundaryHUD::TraceLandscape(const FVector& Start, const FVector& End, FVector& Position) const
{
    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(MinxiongVillageBoundary), true, PlayerOwner ? PlayerOwner->GetPawn() : nullptr);
    FHitResult Hit;
    while (GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, QueryParams))
    {
        const AActor* Actor = Hit.GetActor();
        if (Actor && Actor->IsA<ALandscapeProxy>())
        {
            Position = Hit.ImpactPoint;
            return true;
        }
        if (!Actor)
        {
            return false;
        }
        QueryParams.AddIgnoredActor(Actor);
    }
    return false;
}

bool AMinxiongVillageBoundaryHUD::Contains(const FVillage& Village, const FVector2D& Position)
{
    if (!Village.Bounds.ExpandBy(SharedBoundaryTolerance).IsInside(Position))
    {
        return false;
    }

    for (const FPolygon& Polygon : Village.Polygons)
    {
        if (LocateInRing(Polygon[0], Position) == ERingLocation::Outside)
        {
            continue;
        }
        const bool bInHole = Algo::AnyOf(MakeArrayView(Polygon).RightChop(1), [&Position](const FRing& Ring)
        {
            return LocateInRing(Ring, Position) == ERingLocation::Inside;
        });
        if (!bInHole)
        {
            return true;
        }
    }
    return false;
}

int32 AMinxiongVillageBoundaryHUD::PickVillage(const FVector2D& MousePosition, int32 PreviousHover) const
{
    if (!bOutlinesReady || !PlayerOwner)
    {
        return INDEX_NONE;
    }

    FVector Origin;
    FVector Direction;
    FVector Hit;
    if (!PlayerOwner->DeprojectScreenPositionToWorld(MousePosition.X, MousePosition.Y, Origin, Direction) ||
        !TraceLandscape(Origin, Origin + Direction * 10000000.0, Hit))
    {
        return INDEX_NONE;
    }

    const FVector2D Position(Hit.X, Hit.Y);
    if (Villages.IsValidIndex(PreviousHover) && Contains(Villages[PreviousHover], Position))
    {
        return PreviousHover;
    }
    return Villages.IndexOfByPredicate([&Position](const FVillage& Village) { return Contains(Village, Position); });
}

const TArray<FVector>* AMinxiongVillageBoundaryHUD::GetVillageOutline(int32 VillageIndex) const
{
    return bOutlinesReady && Villages.IsValidIndex(VillageIndex) ? &Villages[VillageIndex].Outline : nullptr;
}

void AMinxiongVillageBoundaryHUD::SetVillageInteraction(int32 HoveredIndex, int32 SelectedIndex, float SelectedLineWidth)
{
    HoveredVillage = HoveredIndex;
    SelectedVillage = SelectedIndex;
    SelectionLineWidth = SelectedLineWidth;
}

void AMinxiongVillageBoundaryHUD::DrawHUD()
{
    Super::DrawHUD();
    if (bOutlinesReady && Canvas && Canvas->Canvas && Canvas->SceneView)
    {
        const float DPIScale = Canvas->Canvas->GetDPIScale();
        DrawBoundaries(DPIScale);
        DrawVillageNames(DPIScale);
    }
}

void AMinxiongVillageBoundaryHUD::DrawBoundaries(float DPIScale)
{
    TArray<FVector> Projected;
    Projected.Reserve(BoundaryPoints.Num());
    for (const FVector& Point : BoundaryPoints)
    {
        Projected.Add(Canvas->Project(Point));
    }

    TArray<FCanvasUVTri> Triangles;
    Triangles.Reserve(Segments.Num() * 2);
    constexpr float PerimeterLineWidth = 2.5f;
    const float Widths[] = {PerimeterLineWidth, HoverLineWidth, SelectionLineWidth};
    const FLinearColor Colors[] = {SelectionColor, HoverColor, SelectionColor};
    const double Margin = FMath::Max3(Widths[0], Widths[1], Widths[2]) / DPIScale;
    for (int32 Style = 0; Style < UE_ARRAY_COUNT(Widths); ++Style)
    {
        for (const FBoundarySegment& Segment : Segments)
        {
            int32 SegmentStyle = INDEX_NONE;
            if (Segment.Neighbor == INDEX_NONE)
            {
                // The single-owner edges form the township perimeter for Minxiong.
                SegmentStyle = 0;
            }
            else if (Segment.BelongsTo(SelectedVillage))
            {
                SegmentStyle = 2;
            }
            else if (Segment.BelongsTo(HoveredVillage))
            {
                SegmentStyle = 1;
            }
            if (SegmentStyle != Style)
            {
                continue;
            }

            const FVector& A = Projected[Segment.Start];
            const FVector& B = Projected[Segment.End];
            if (A.Z <= 0.0 || B.Z <= 0.0 || FMath::Max(A.X, B.X) < -Margin || FMath::Max(A.Y, B.Y) < -Margin ||
                FMath::Min(A.X, B.X) > Canvas->ClipX + Margin || FMath::Min(A.Y, B.Y) > Canvas->ClipY + Margin)
            {
                continue;
            }

            AppendStroke(Triangles, FVector2D(A.X, A.Y), FVector2D(B.X, B.Y), Widths[Style] / DPIScale, Colors[Style]);
        }
    }

    if (!Triangles.IsEmpty())
    {
        FCanvasTriangleItem Item(Triangles, GWhiteTexture);
        Item.BlendMode = SE_BLEND_Translucent;
        Canvas->DrawItem(Item);
    }
}

void AMinxiongVillageBoundaryHUD::DrawVillageNames(float DPIScale)
{
    const bool bShowSelected = Villages.IsValidIndex(SelectedVillage);
    const bool bShowHover = Villages.IsValidIndex(HoveredVillage) && HoveredVillage != SelectedVillage;
    if (!bShowSelected && !bShowHover)
    {
        return;
    }

    static const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 16);
    const TSharedPtr<FSlateFontCache> FontCache = FEngineFontServices::Get().GetFontCache();
    if (!FontCache)
    {
        return;
    }

    const FVector2D Viewport(Canvas->ClipX, Canvas->ClipY);
    const auto DrawName = [this, &FontCache, &Viewport, DPIScale](int32 VillageIndex)
    {
        const FVillage& Village = Villages[VillageIndex];
        const FVector Anchor = Canvas->Project(BoundaryPoints[Village.LabelIndex]);
        const FShapedGlyphSequenceRef Glyphs = FontCache->ShapeUnidirectionalText(Village.Name.ToString(), Font, DPIScale,
            TextBiDi::ETextDirection::LeftToRight, ETextShapingMethod::Auto);
        FCanvasShapedTextItem Item(FVector2D::ZeroVector, Glyphs, FLinearColor::White);
        Item.EnableShadow(FLinearColor::Black);
        const FVector2D Size = FVector2D(Glyphs->GetMeasuredWidth(), Glyphs->GetMaxTextHeight()) / DPIScale;
        const FVector2D LabelCenter = Anchor.Z > 0.0 ? FVector2D(Anchor.X, Anchor.Y) : FVector2D(Viewport.X * 0.5, 0.0);
        Item.Position = ClampLabel(LabelCenter - Size * 0.5, Size, Viewport);
        Canvas->DrawItem(Item);
    };

    if (bShowHover)
    {
        DrawName(HoveredVillage);
    }
    if (bShowSelected)
    {
        DrawName(SelectedVillage);
    }
}
