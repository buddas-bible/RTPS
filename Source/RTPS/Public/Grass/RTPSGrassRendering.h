#pragma once

#include "CoreMinimal.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"

class FRTPSGrassState;
class UInstancedStaticMeshComponent;
struct FRTPSGrassStateCell;

struct FRTPSGrassRenderCell
{
    float ScorchAmount = 0.0f;
    bool bConsumed = false;
};

class FRTPSGrassRendering
{
public:
#pragma region Cell Rendering

    // 시뮬레이션 상태 변환
    static FRTPSGrassRenderCell ResolveCell(
        const FRTPSGrassState& GrassState,
        const FIntPoint& Coordinates );

    static TOptional<FRTPSGrassRenderCell> ResolveFinalizedCell( const FRTPSGrassStateCell* State );

#pragma endregion

public:
#pragma region Instance Collection

    static void CollectInstanceUpdates(
        const UInstancedStaticMeshComponent& Component,
        const FRTPSGrassState& GrassState,
        const TSet<FIntPoint>& DirtyCells,
        TMap<int32, FRTPSGrassRenderCell>& OutInstanceUpdates );

#pragma endregion

public:
#pragma region Instance Rendering

    // 개별 인스턴스 그을림 적용
    static bool ApplyScorch(
        UInstancedStaticMeshComponent& Component,
        int32 InstanceIndex,
        float ScorchAmount );

    // 인스턴스 일괄 제거
    static bool RemoveConsumedInstances(
        UInstancedStaticMeshComponent& Component,
        const TArray<int32>& InstanceIndices );

    // 컴포넌트 단위 렌더링 갱신 통합
    static bool ApplyInstances(
        UInstancedStaticMeshComponent& Component,
        const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates );

    static bool ApplyFinalizedInstances(
        UInstancedStaticMeshComponent& Component,
        const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates,
        TFunctionRef<bool( TArray<int32>& )> RemoveInstances );

#pragma endregion

private:
    static bool ApplyInstanceUpdates(
        UInstancedStaticMeshComponent& Component,
        const TMap<int32, FRTPSGrassRenderCell>& InstanceUpdates,
        TFunctionRef<bool( TArray<int32>& )> RemoveInstances,
        bool bCanExpandCustomData );
};
