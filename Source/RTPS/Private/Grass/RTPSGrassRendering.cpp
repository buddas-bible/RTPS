#include "Grass/RTPSGrassRendering.h"

#include "Grass/RTPSGrassState.h"
#include "Components/InstancedStaticMeshComponent.h"


namespace
{
constexpr int32 GrassScorchChannel = 2;

void AddScorchChannel( UInstancedStaticMeshComponent& Component )
{
    const int32 OldStride = Component.NumCustomDataFloats;
    const TArray<float> OldData = Component.PerInstanceSMCustomData;
    Component.SetNumCustomDataFloats( GrassScorchChannel + 1 );
    for( int32 Index = 0; OldStride > 0 && Index < Component.GetInstanceCount(); ++Index )
    {
        Component.SetCustomData( Index, MakeArrayView( OldData.GetData() + Index * OldStride, OldStride ), false );
    }
}
}

#pragma region Cell Rendering

FRTPSGrassRenderCell FRTPSGrassRendering::ResolveCell( const FRTPSGrassState& GrassState, const FIntPoint& Coordinates )
{
    FRTPSGrassRenderCell Result;

    const FRTPSGrassStateCell* State = GrassState.FindCell( Coordinates );

    if( !State )
    {
        return Result;
    }

    Result.ScorchAmount = State->ScorchAmount;      // 시뮬레이션이랑 렌더링 판단이 중복되지 않게 함
    Result.bConsumed = State->FireState == ERTPSGrassFireState::Consumed;

    return Result;
}

TOptional<FRTPSGrassRenderCell> FRTPSGrassRendering::ResolveFinalizedCell( const FRTPSGrassStateCell* State )
{
    if( !State || !State->IsBurnt() )
    {
        return {};
    }

    return FRTPSGrassRenderCell{ 1.0f, State->FireState == ERTPSGrassFireState::Consumed };
}

#pragma endregion

#pragma region Instance Collection

void FRTPSGrassRendering::CollectInstanceUpdates(
    const UInstancedStaticMeshComponent& Component,
    const FRTPSGrassState& GrassState,
    const TSet<FIntPoint>& DirtyCells,
    TMap<int32, FRTPSGrassRenderCell>& OutInstanceUpdates )
{
    OutInstanceUpdates.Reset();

    if( DirtyCells.IsEmpty() )
    {
        return;
    }

    const int32 InstanceCount = Component.GetInstanceCount();

    for( int32 Index = 0; Index < InstanceCount; ++Index )
    {
        FTransform Transform;

        if( !Component.GetInstanceTransform( Index, Transform, true ) )
        {
            continue;
        }

        const FVector Location = Transform.GetLocation();

        const FIntPoint Coordinates =
            FRTPSGrassGrid::WorldToCell( FVector2D( Location ) );

        if( !DirtyCells.Contains( Coordinates ) )
        {
            continue;
        }

        OutInstanceUpdates.Add(
            Index,
            ResolveCell( GrassState, Coordinates )
        );
    }
}

#pragma endregion

#pragma region Instance Rendering

bool FRTPSGrassRendering::ApplyScorch( UInstancedStaticMeshComponent& Component, int32 InstanceIndex, float ScorchAmount )
{
    if( InstanceIndex < 0 ||
        InstanceIndex >= Component.GetInstanceCount() )
    {
        return false;
    }

    if( Component.NumCustomDataFloats <= GrassScorchChannel )
    {
        return false;
    }

    if( !FMath::IsFinite( ScorchAmount ) )
    {
        return false;
    }

    return Component.SetCustomDataValue(
        InstanceIndex,
        GrassScorchChannel,
        FMath::Clamp( ScorchAmount, 0.0f, 1.0f ),
        false   // 잔디 인스턴스마다 랜더 상태 갱신을 하지 않도록
    );
}

bool FRTPSGrassRendering::RemoveConsumedInstances( UInstancedStaticMeshComponent& Component, const TArray<int32>& InstanceIndices )
{
    if( InstanceIndices.IsEmpty() )
    {
        return true;
    }

    const int32 InstanceCount = Component.GetInstanceCount();

    TArray<int32> SortedIndices;
    SortedIndices.Reserve( InstanceIndices.Num() );

    for( const int32 Index : InstanceIndices )
    {
        if( Index < 0 || Index >= InstanceCount )
        {
            return false;
        }

        SortedIndices.Add( Index );
    }

    SortedIndices.Sort(
        []( int32 A, int32 B )
        {
            return A > B;
        }
    );

    int32 WriteIndex = 1;

    for( int32 ReadIndex = 1; ReadIndex < SortedIndices.Num(); ++ReadIndex )
    {
        if( SortedIndices[ReadIndex] != SortedIndices[WriteIndex - 1] )
        {
            SortedIndices[WriteIndex++] = SortedIndices[ReadIndex];
        }
    }

    SortedIndices.SetNum( WriteIndex );

    return Component.RemoveInstances( SortedIndices, true );
}

bool FRTPSGrassRendering::ApplyInstances(
    UInstancedStaticMeshComponent& Component,
    const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates )
{
    return ApplyInstanceUpdates( Component, InstanceUpdates,
        [&Component]( TArray<int32>& Indices ) { return RemoveConsumedInstances( Component, Indices ); }, false );
}

bool FRTPSGrassRendering::ApplyFinalizedInstances(
    UInstancedStaticMeshComponent& Component,
    const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates,
    TFunctionRef<bool( TArray<int32>& )> RemoveInstances )
{
    return ApplyInstanceUpdates( Component, InstanceUpdates, RemoveInstances, true );
}

bool FRTPSGrassRendering::ApplyInstanceUpdates(
    UInstancedStaticMeshComponent& Component,
    const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates,
    TFunctionRef<bool( TArray<int32>& )> RemoveInstances,
    bool bCanExpandCustomData )
{
    if( InstanceUpdates.IsEmpty() )
    {
        return true;
    }

    const int32 InstanceCount = Component.GetInstanceCount();

    TArray<int32> ConsumedIndices;

    // 유효성 검사 및 제거 대상 수집
    for( const auto& Pair : InstanceUpdates )
    {
        const int32 InstanceIndex = Pair.Key;
        const FRTPSGrassRenderCell& Cell = Pair.Value;

        if( InstanceIndex < 0 || InstanceIndex >= InstanceCount )
        {
            return false;
        }

        if( Cell.bConsumed )
        {
            ConsumedIndices.Add( InstanceIndex );
            continue;
        }

        if( !FMath::IsFinite( Cell.ScorchAmount ) )
        {
            return false;
        }
    }

    bool bScorchUpdated = false;
    const bool bHasScorchUpdates = ConsumedIndices.Num() < InstanceUpdates.Num();
    if( bHasScorchUpdates && Component.PerInstanceSMCustomData.Num() < InstanceCount * Component.NumCustomDataFloats )
    {
        return false;
    }
    if( bHasScorchUpdates && Component.NumCustomDataFloats <= GrassScorchChannel )
    {
        if( !bCanExpandCustomData )
        {
            return false;
        }
        AddScorchChannel( Component );
        bScorchUpdated = true;
    }

    // Write while the collected indices still refer to the same roots.
    for( const auto& Pair : InstanceUpdates )
    {
        if( Pair.Value.bConsumed )
        {
            continue;
        }

        const float ScorchAmount = FMath::Clamp( Pair.Value.ScorchAmount, 0.0f, 1.0f );
        const int32 DataIndex = Pair.Key * Component.NumCustomDataFloats + GrassScorchChannel;
        if( Component.PerInstanceSMCustomData[DataIndex] == ScorchAmount )
        {
            continue;
        }

        if( !ApplyScorch( Component, Pair.Key, ScorchAmount ) )
        {
            if( bScorchUpdated )
            {
                Component.MarkRenderStateDirty();
            }

            return false;
        }

        bScorchUpdated = true;
    }

    // 완전히 연소된 인스턴스 제거
    const bool bRemovalSucceeded = ConsumedIndices.IsEmpty() || RemoveInstances( ConsumedIndices );

    // 그을림에 의한 렌더 상태 갱신
    if( bScorchUpdated )
    {
        Component.MarkRenderStateDirty();
    }

    return bRemovalSucceeded;
}

#pragma endregion
