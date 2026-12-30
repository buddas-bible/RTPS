#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Grass/RTPSGrassLandscapeData.h"
#include "PCGComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "LandscapeComponent.h"
#include "LandscapeProxy.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
constexpr int32 FireMapSize = 2048;
constexpr int32 FireMapHalf = FireMapSize / 2;
constexpr int32 RemovalBudget = 512;
}

// PCG builds these buckets while collecting the original root positions.
// Unmanaged components and components in transition retain the engine query.
TArray<int32> URTPSVegetationGridSubsystem::QueryGrassRoots(UInstancedStaticMeshComponent& Component, const FBox& Bounds) const
{
    const auto* Roots = RootIndices.Find(&Component);
    const FIntPoint First = CellCoordinates(Bounds.Min);
    const FIntPoint Last = CellCoordinates(Bounds.Max);
    if (!Roots || Roots->Keys.Num() != Component.GetInstanceCount() ||
        !Roots->Transform.Equals(Component.GetComponentTransform()) ||
        Last.X - First.X > 64 || Last.Y - First.Y > 64)
    {
        return Component.GetInstancesOverlappingBox(Bounds, true);
    }
    TArray<int32> Result;
    for (int32 Y = First.Y; Y <= Last.Y; ++Y)
    {
        for (int32 X = First.X; X <= Last.X; ++X)
        {
            if (const auto* Bucket = Roots->Cells.Find(FIntPoint(X,Y)))
            {
                Result.Append(*Bucket);
            }
        }
    }
    return Result;
}

void URTPSVegetationGridSubsystem::UpdateRootIndices(UInstancedStaticMeshComponent& Component,
    TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
    FRootIndex* Roots = RootIndices.Find(&Component);
    if (!Roots) return;
    using EChange = FInstancedStaticMeshDelegates::EInstanceIndexUpdateType;
    const int32 Last = Roots->Keys.Num() - 1;
    const int32 Removed = Updates[0].Index;
    // Only a tail removal or the exact remove-at-swap pair can be patched in place.
    if (Updates[0].Type != EChange::Removed || !Roots->Keys.IsValidIndex(Removed) ||
        Component.GetInstanceCount() != Last ||
        !( (Removed == Last && Updates.Num() == 1) ||
           (Updates.Num() == 2 && Updates[1].Type == EChange::Relocated &&
            Updates[1].Index == Removed && Updates[1].OldIndex == Last) ))
    {
        RootIndices.Remove(&Component);
        return;
    }
    Roots->Cells.FindChecked(Roots->Keys[Removed]).RemoveSingleSwap(Removed);
    if (Removed != Last)
    {
        auto& Bucket = Roots->Cells.FindChecked(Roots->Keys[Last]);
        Bucket.RemoveSingleSwap(Last);
        Bucket.Add(Removed);
    }
    Roots->Keys.RemoveAtSwap(Removed, 1, EAllowShrinking::No);
}

// The leaf shader already uses both collection slots. Publish once per shared
// material, including materials first created after a PCG rebuild.
void URTPSVegetationGridSubsystem::SetMeadowLeafLighting(FLinearColor KeyDirection, float Phase)
{
    LeafKey = KeyDirection;
    LeafPhase = Phase;
    for (const auto& Pair : FireMaterials)
    {
        if (Pair.Value) ApplyLeafLighting(*Pair.Value);
    }
}

void URTPSVegetationGridSubsystem::ApplyLeafLighting(UMaterialInstanceDynamic& Material) const
{
    Material.SetVectorParameterValue(TEXT("Meadow Leaf Key"), LeafKey);
    Material.SetScalarParameterValue(TEXT("Meadow Leaf Phase"), LeafPhase);
}

void URTPSVegetationGridSubsystem::SetBendField(UTextureRenderTarget2D* Target, float InverseExtent)
{
    BendField = Target;
    BendInverseExtent = Target ? InverseExtent : 0.f;
    for (const auto& Pair : FireMaterials)
    {
        if (!Pair.Value) continue;
        Pair.Value->SetTextureParameterValue(TEXT("MeadowBend"), Target);
        Pair.Value->SetScalarParameterValue(TEXT("MeadowInverseExtent"), BendInverseExtent);
    }
}

// Landscape uses a separate material instance per component and LOD. Share the
// leaf textures, including their incremental updates, without modifying saved tiles.
void URTPSVegetationGridSubsystem::BindGroundMaps(ULevel* AddedLevel)
{
    UWorld* World = GetWorld();
    if (!World->IsGameWorld() || (!GrassTypeTexture && !FireStateTexture)) return;

    for (ALandscapeProxy* Proxy : TActorRange<ALandscapeProxy>(World))
    {
        if ((AddedLevel && Proxy->GetLevel() != AddedLevel) || Proxy->LandscapeComponents.IsEmpty()) continue;
        UMaterialInterface* Ground = Proxy->GetLandscapeMaterial();
        UTexture* Placeholder = nullptr;
        if (!Ground || !Ground->GetTextureParameterValue(FMaterialParameterInfo(TEXT("GrassTypeMap")), Placeholder)) continue;

        // The cooked map can predate dynamic landscape materials. Already registered
        // components need the same LOD array that OnRegister builds for new ones.
        const bool bEnable = !Proxy->bUseDynamicMaterialInstance;
        for (ULandscapeComponent* Tile : Proxy->LandscapeComponents)
        {
            if (!IsValid(Tile) || !Tile->IsRegistered()) continue;
            auto& MIDs = Tile->MaterialInstancesDynamic;
            if (bEnable)
            {
                MIDs.Reset(Tile->MaterialInstances.Num());
                for (UMaterialInstanceConstant* Parent : Tile->MaterialInstances)
                    MIDs.Add(UMaterialInstanceDynamic::Create(Parent, Tile));
            }
            for (UMaterialInstanceDynamic* MID : MIDs)
            {
                if (!MID) continue;
                if (GrassTypeTexture) MID->SetTextureParameterValue(TEXT("GrassTypeMap"), GrassTypeTexture);
                if (FireStateTexture) MID->SetTextureParameterValue(TEXT("GrassFireState"), FireStateTexture);
            }
        }
        if (bEnable)
        {
            Proxy->bUseDynamicMaterialInstance = true;
            for (ULandscapeComponent* Tile : Proxy->LandscapeComponents)
                if (IsValid(Tile) && Tile->IsRegistered()) Tile->MarkRenderStateDirty();
        }
    }
}

void URTPSVegetationGridSubsystem::BindFireState(UInstancedStaticMeshComponent& Component)
{
    if (!GetWorld()->IsGameWorld() || !FApp::CanEverRender() || GetWorld()->GetNetMode() == NM_DedicatedServer) return;
    UMaterialInterface* Source = Component.GetMaterial(0);
    if (!Source) return;
    for (const auto& Pair : FireMaterials)
    {
        if (Pair.Value == Source) return;
    }
    if (!FireStateTexture)
    {
        TArray<uint8> Empty;
        Empty.SetNumZeroed(FireMapSize * FireMapSize);
        FireStateTexture = UTexture2D::CreateTransient(FireMapSize, FireMapSize, PF_G8, NAME_None,
            TConstArrayView64<uint8>(Empty.GetData(), Empty.Num()));
        if (!FireStateTexture) return;
        FireStateTexture->SRGB = false;
        FireStateTexture->Filter = TF_Nearest;
        FireStateTexture->NeverStream = true;
        FireStateTexture->UpdateResource();
        BindGroundMaps();
    }
    auto& Material = FireMaterials.FindOrAdd(Source);
    if (!Material)
    {
        Material = UMaterialInstanceDynamic::Create(Source, this);
        if (LeafPhase >= 0.f) ApplyLeafLighting(*Material);
        Material->SetTextureParameterValue(TEXT("GrassFireState"), FireStateTexture);
        if (BendField)
        {
            Material->SetTextureParameterValue(TEXT("MeadowBend"), BendField);
            Material->SetScalarParameterValue(TEXT("MeadowInverseExtent"), BendInverseExtent);
        }
        if (GrassTypeTexture)
        {
            Material->SetTextureParameterValue(TEXT("GrassTypeMap"), GrassTypeTexture);
        }
        else
        {
            ScheduleGrassTypeRefresh();
        }
        Material->SetScalarParameterValue(TEXT("GrassFireMapSize"), FireMapSize);
    }
    Component.SetMaterial(0, Material);
}

bool URTPSVegetationGridSubsystem::WriteFireState(FIntPoint Coordinates, bool bConsumed)
{
    if (!FireStateTexture || Coordinates.X < -FireMapHalf || Coordinates.Y < -FireMapHalf ||
        Coordinates.X >= FireMapHalf || Coordinates.Y >= FireMapHalf) return false;
    // One texel per metre. Upload memory is released on the render thread.
    auto* Region = new FUpdateTextureRegion2D(Coordinates.X + FireMapHalf, Coordinates.Y + FireMapHalf, 0, 0, 1, 1);
    FireStateTexture->UpdateTextureRegions(0, 1, Region, 1, 1, new uint8(bConsumed ? 255 : 128),
        [](uint8* Pixel, const FUpdateTextureRegion2D* Rect) { delete Pixel; delete Rect; });
    return true;
}

void URTPSVegetationGridSubsystem::QueueConsumed(FIntPoint Coordinates)
{
    const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin(Coordinates);
    for (auto* Component : QueryGrassComponents(FBox2D(Min, Min + FVector2D(FRTPSGrassGrid::CellSizeCm))))
    {
        PendingConsumption.FindOrAdd(Component).Add(Coordinates);
    }
    auto& Timers = GetWorld()->GetTimerManager();
    if (!Timers.IsTimerActive(ConsumptionTimer))
    {
        Timers.SetTimer(ConsumptionTimer, this, &ThisClass::FlushConsumed, 1.0f, false);
    }
}

void URTPSVegetationGridSubsystem::FlushConsumed()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(RTPS_FlushConsumed);
    // Resolve live indices just before removal: a cut or PCG rebuild can renumber roots.
    auto It = PendingConsumption.CreateIterator();
    if (!It) return;
    auto* Component = It.Key().Get();
    if (!IsValid(Component) || !Component->IsRegistered() || !GetGrassMaterial(*Component))
    {
        It.RemoveCurrent();
    }
    else
    {
        TArray<int32> Indices;
        int32 CellsLeft = 16;
        for (auto Cell = It.Value().CreateIterator(); Cell && CellsLeft-- > 0; ++Cell)
        {
            const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin(*Cell);
            const FVector2D Max = Min + FVector2D(FRTPSGrassGrid::CellSizeCm);
            const FBox Box(FVector(Min, -WORLD_MAX), FVector(Max, WORLD_MAX));
            for (int32 Index : QueryGrassRoots(*Component, Box))
            {
                FTransform Root;
                if (Component->GetInstanceTransform(Index, Root, true) && CellCoordinates(Root.GetLocation()) == *Cell)
                {
                    Indices.Add(Index);
                    if (Indices.Num() == RemovalBudget) break;
                }
            }
            if (Indices.Num() == RemovalBudget) break;
            Cell.RemoveCurrent();
        }
        if (It.Value().IsEmpty()) It.RemoveCurrent();
        if (!Indices.IsEmpty())
        {
            GetWorld()->GetSubsystem<URTPSGrassStumpSubsystem>()->RemoveGrassInstances(*Component, Indices);
        }
    }
    if (!PendingConsumption.IsEmpty())
    {
        GetWorld()->GetTimerManager().SetTimer(ConsumptionTimer, this, &ThisClass::FlushConsumed, 0.05f, false);
    }
}

#if WITH_EDITOR
bool URTPSVegetationGridSubsystem::RefreshGrassPreview(float)
{
    if (!LandscapeGrassSources.IsEmpty())
    {
        for (auto* PCG : TObjectRange<UPCGComponent>())
        {
            if (IsValid(PCG) && PCG->GetWorld() == GetWorld()) TrackPCGGrassSource(*PCG);
        }
    }
    RefreshGrassTypes();
    PreviewRefresh.Reset();
    return false;
}
#endif

void URTPSVegetationGridSubsystem::ScheduleGrassTypeRefresh()
{
    if (!FApp::CanEverRender() || GetWorld()->IsNetMode(NM_DedicatedServer) || TypeRefreshTimer.IsValid()) return;
#if WITH_EDITOR
    // Editor worlds do not advance gameplay timers. Coalesce actor registrations until the next editor tick.
    if (GetWorld()->WorldType == EWorldType::Editor)
    {
        if (!PreviewRefresh.IsValid())
            PreviewRefresh = FTSTicker::GetCoreTicker().AddTicker(
                FTickerDelegate::CreateUObject(this, &ThisClass::RefreshGrassPreview));
        return;
    }
#endif
    TypeRefreshTimer = GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::RefreshGrassTypes);
}

void URTPSVegetationGridSubsystem::RefreshGrassTypes()
{
    TypeRefreshTimer.Invalidate();
    if (LandscapeGrassSources.IsEmpty() && PCGGrassSources.IsEmpty() && !GrassTypeTexture) return;

    // Sparse, separate from the irreversible fire mask. 0 = use global moisture.
    TMap<FIntPoint, uint8> Values;
    auto Encode = [](ERTPSGrassType Type) -> uint8
    {
        return Type == ERTPSGrassType::Dry ? 170 : Type == ERTPSGrassType::Normal ? 85 : 255;
    };
    for (const auto& Override : MoistureOverrides)
        Values.Add(Override.Key, Encode(ClassifyGrass(Override.Value)));
    for (const auto& Weak : LandscapeGrassSources)
    {
        const auto* Data = Weak.Get();
        if (!Data) continue;
        for (const auto& Sample : Data->GetBakedCells())
        {
            FRTPSGrassLayerWeights Weights;
            if (GetLandscapeGrassWeights(Sample.Key, Weights))
            {
                const auto Type = ResolveLandscapeGrassType(Weights);
                if (Type.IsSet()) Values.Add(Sample.Key, Encode(*Type));
            }
        }
    }
    for (const auto& Entry : PCGGrassSources)
    {
        if (!Entry.Key.IsValid() || Entry.Value.bAwaitingGeneration) continue;
        for (const auto& Cell : Entry.Value.Cells)
        {
            if (Cell.Value.Source != ERTPSGrassDataSource::PCG) continue;
            FPCGGrassCell Authored;
            if (GetAuthoredGrassCell(Cell.Key, Authored) && Authored.RootCount)
                Values.Add(Cell.Key, Encode(Authored.Type));
        }
    }

    // Merge updates from streaming and PCG into one bounded upload.
    FIntPoint Min(FireMapSize,FireMapSize), Max(-1,-1);
    auto Include = [&](FIntPoint Cell)
    {
        if (Cell.X < -FireMapHalf || Cell.X >= FireMapHalf || Cell.Y < -FireMapHalf || Cell.Y >= FireMapHalf) return;
        const FIntPoint Pixel = Cell + FIntPoint(FireMapHalf,FireMapHalf);
        Min = Min.ComponentMin(Pixel);
        Max = Max.ComponentMax(Pixel);
    };
    for (const auto& V : Values)
        if (GrassTypePixels.FindRef(V.Key) != V.Value) Include(V.Key);
    for (const auto& V : GrassTypePixels)
        if (!Values.Contains(V.Key)) Include(V.Key);
    if (Max.X < Min.X) return;
    if (!GrassTypeTexture)
    {
        TArray64<uint8> Empty;
        Empty.SetNumZeroed(FireMapSize * FireMapSize);
        GrassTypeTexture = UTexture2D::CreateTransient(FireMapSize, FireMapSize, PF_G8, NAME_None, Empty);
        if (!GrassTypeTexture) return;
        GrassTypeTexture->SRGB = false;
        GrassTypeTexture->Filter = TF_Nearest;
        GrassTypeTexture->NeverStream = true;
        GrassTypeTexture->UpdateResource();
        BindGroundMaps();
        for (const auto& Material : FireMaterials)
            if (Material.Value) Material.Value->SetTextureParameterValue(TEXT("GrassTypeMap"), GrassTypeTexture);
#if WITH_EDITOR
        // Preview without saving a transient material on a PCG component.
        if (GetWorld()->WorldType == EWorldType::Editor)
        {
            auto* Base = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Materials/M_Grass3.M_Grass3"));
            UTexture* Placeholder = nullptr;
            if (Base && Base->GetTextureParameterValue(FMaterialParameterInfo(TEXT("GrassTypeMap")), Placeholder) && Placeholder)
            {
                PreviewGrass = Base;
                Base->OverrideTexture(Placeholder, GrassTypeTexture, GetWorld()->GetFeatureLevel());
            }
        }
#endif
    }
    const int32 Width = Max.X - Min.X + 1;
    const int32 Height = Max.Y - Min.Y + 1;
    auto* Pixels = new uint8[Width * Height]();
    for (const auto& V : Values)
    {
        const int32 X = V.Key.X + FireMapHalf - Min.X;
        const int32 Y = V.Key.Y + FireMapHalf - Min.Y;
        if (X >= 0 && Y >= 0 && X < Width && Y < Height) Pixels[Y * Width + X] = V.Value;
    }
    GrassTypePixels = MoveTemp(Values);
    auto* Region = new FUpdateTextureRegion2D(Min.X,Min.Y,0,0,Width,Height);
    GrassTypeTexture->UpdateTextureRegions(0, 1, Region, Width, 1, Pixels,
        [](uint8* Bytes, const FUpdateTextureRegion2D* Rect) { delete[] Bytes; delete Rect; });
}
