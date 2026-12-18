#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"
#include "Containers/Array.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UWorld;
class UNiagaraSystem;
class UNiagaraComponent;

struct FRTPSGrassFireEffectCell;
struct FRTPSGrassFireEffectGroup;
struct FRTPSGrassFireEffectSelection;

enum class ERTPSGrassFireVisualMode : uint8
{
    FixedFlameSize,
    ScaledFlameSize
};

class FRTPSGrassFireEffectManager
{
public:
#pragma region Constructor

    FRTPSGrassFireEffectManager() = default;
    FRTPSGrassFireEffectManager( const FRTPSGrassFireEffectManager& ) = delete;
    FRTPSGrassFireEffectManager& operator=( const FRTPSGrassFireEffectManager& ) = delete;

#pragma endregion

public:
#pragma region Settings

    void SetVisualMode( ERTPSGrassFireVisualMode Mode );

    ERTPSGrassFireVisualMode GetVisualMode() const;

    void SetWindVelocity( const FVector& InWindVelocity );

    const FVector& GetWindVelocity() const;

#pragma endregion

public:
#pragma region Management

    void Update(
        UWorld& World,
        UNiagaraSystem* NearSystem,
        UNiagaraSystem* FarSystem,
        const FRTPSGrassFireEffectSelection& Selection );

    void Clear();   // 월드 서브시스템 종료 시 , 모든 화재 효과를 강제로 초기화할 때 , 화재 효과 시스템을 비활성화 할 때

#pragma endregion

private:
#pragma region Near Effects

    void UpdateNearEffects(
        UWorld& World,
        UNiagaraSystem* System,
        const TArray<FRTPSGrassFireEffectCell>& Effects );

#pragma endregion

private:
#pragma region Far Effects

    void UpdateFarEffects(
        UWorld& World,
        UNiagaraSystem* System,
        const TArray<FRTPSGrassFireEffectGroup>& Effects );

#pragma endregion

private:
#pragma region Data

    ERTPSGrassFireVisualMode VisualMode = ERTPSGrassFireVisualMode::FixedFlameSize;

    TMap<FIntPoint, TWeakObjectPtr<UNiagaraComponent>> NearComponents;
    TMap<FIntPoint, TWeakObjectPtr<UNiagaraComponent>> FarComponents;

    FVector WindVelocity = FVector::ZeroVector;

#pragma endregion
};