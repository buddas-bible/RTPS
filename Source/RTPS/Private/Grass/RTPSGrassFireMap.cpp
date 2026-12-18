#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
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

void URTPSVegetationGridSubsystem::BindFireState(UInstancedStaticMeshComponent& Component)
{
    if (!FApp::CanEverRender() || GetWorld()->GetNetMode() == NM_DedicatedServer) return;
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
    }
    auto& Material = FireMaterials.FindOrAdd(Source);
    if (!Material)
    {
        Material = UMaterialInstanceDynamic::Create(Source, this);
        Material->SetTextureParameterValue(TEXT("GrassFireState"), FireStateTexture);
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
