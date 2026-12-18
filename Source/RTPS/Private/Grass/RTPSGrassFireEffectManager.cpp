#include "Grass/RTPSGrassFireEffectManager.h"

#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "Containers/Set.h"
#include "Grass/RTPSGrassFireEffects.h"

namespace
{

UNiagaraComponent* SpawnFireEffect(
    UWorld& World,
    UNiagaraSystem* System,
    const FVector& Location )
{
    if( !IsValid( System ) || Location.ContainsNaN() )
    {
        return nullptr;
    }

    return UNiagaraFunctionLibrary::SpawnSystemAtLocation(
        &World,
        System,
        Location,
        FRotator::ZeroRotator,
        FVector::OneVector,
        false,      // bAutoDestroy
        false,      // bAutoActivate
        ENCPoolMethod::None,
        false       // bPreCullCheck
    );
}

template< typename TEffect, typename TPredicate, typename TUpdater >
void UpdateEffectComponents(
    UWorld& World,
    UNiagaraSystem* System,
    const TArray<TEffect>& Effects,
    TMap<FIntPoint, TWeakObjectPtr<UNiagaraComponent>>& Components,
    TPredicate IsValidEffect,
    TUpdater UpdateParameters )
{
    TSet<FIntPoint> DesiredCoordinates;

    if( IsValid( System ) )
    {
        DesiredCoordinates.Reserve( Effects.Num() );

        for( const TEffect& Effect : Effects )
        {
            if( IsValidEffect( Effect ) )
            {
                DesiredCoordinates.Add( Effect.Coordinates );
            }
        }
    }

    // 더 이상 필요하지 않은 컴포넌트 제거
    for( auto It = Components.CreateIterator(); It; ++It )
    {
        UNiagaraComponent* Component = It.Value().Get();

        if( !Component ||
            !DesiredCoordinates.Contains( It.Key() ) )
        {
            if( Component )
            {
                Component->DestroyComponent();
            }

            It.RemoveCurrent();
        }
    }

    if( !IsValid( System ) )
    {
        return;
    }

    // 기존 컴포넌트 갱신 및 신규 컴포넌트 생성
    for( const TEffect& Effect : Effects )
    {
        if( !IsValidEffect( Effect ) )
        {
            continue;
        }

        if( const auto* Existing = Components.Find( Effect.Coordinates ) )
        {
            if( UNiagaraComponent* Component = Existing->Get() )
            {
                if( Component->GetAsset() == System &&
                    Component->GetWorld() == &World )
                {
                    Component->SetWorldLocation( Effect.Location );

                    UpdateParameters( *Component, Effect );

                    if( !Component->IsActive() )
                    {
                        Component->Activate();
                    }

                    continue;
                }

                Component->DestroyComponent();
            }

            Components.Remove( Effect.Coordinates );
        }

        UNiagaraComponent* Component = SpawnFireEffect( World, System, Effect.Location );

        if( IsValid( Component ) )
        {
            UpdateParameters( *Component, Effect );

            Component->Activate();

            Components.Add( Effect.Coordinates, Component );
        }
    }
}

}

#pragma region Settings

void FRTPSGrassFireEffectManager::SetVisualMode( ERTPSGrassFireVisualMode Mode )
{
    VisualMode = Mode;
}

ERTPSGrassFireVisualMode FRTPSGrassFireEffectManager::GetVisualMode() const
{
    return VisualMode;
}

void FRTPSGrassFireEffectManager::SetWindVelocity( const FVector& InWindVelocity )
{
    WindVelocity = InWindVelocity.ContainsNaN()
        ? FVector::ZeroVector : InWindVelocity;
}

const FVector& FRTPSGrassFireEffectManager::GetWindVelocity() const
{
    return WindVelocity;
}

#pragma endregion

#pragma region Management

void FRTPSGrassFireEffectManager::Update(
    UWorld& World,
    UNiagaraSystem* NearSystem,
    UNiagaraSystem* FarSystem,
    const FRTPSGrassFireEffectSelection& Selection )
{
    UpdateNearEffects(
        World,
        NearSystem,
        Selection.NearEffects
    );

    UpdateFarEffects(
        World,
        FarSystem,
        Selection.FarEffects
    );
}

void FRTPSGrassFireEffectManager::Clear()
{
    for( const auto& Pair : NearComponents )
    {
        if( UNiagaraComponent* Component = Pair.Value.Get() )
        {
            Component->DestroyComponent();
        }
    }

    for( const auto& Pair : FarComponents )
    {
        if( UNiagaraComponent* Component = Pair.Value.Get() )
        {
            Component->DestroyComponent();
        }
    }

    NearComponents.Reset();
    FarComponents.Reset();
}

#pragma endregion

#pragma region Near Effects

void FRTPSGrassFireEffectManager::UpdateNearEffects(
    UWorld& World,
    UNiagaraSystem* System,
    const TArray<FRTPSGrassFireEffectCell>& Effects )
{
    UpdateEffectComponents(
        World,
        System,
        Effects,
        NearComponents,
        []( const FRTPSGrassFireEffectCell& Effect )
        {
            return !Effect.Location.ContainsNaN();
        },
        [this]( UNiagaraComponent& Component, const FRTPSGrassFireEffectCell& Effect )
        {
            const float Intensity = Effect.IntensityScale * ( 1.0f - FMath::Clamp(
                Effect.BurnProgress,
                0.0f,
                1.0f
            ) );

            Component.SetVariableFloat(
                TEXT( "User.FireIntensity" ),
                Intensity
            );

            Component.SetVariableVec3(
                TEXT( "User.WindVelocity" ),
                WindVelocity
            );
        }
    );
}

#pragma endregion

#pragma region Far Effects

void FRTPSGrassFireEffectManager::UpdateFarEffects(
    UWorld& World,
    UNiagaraSystem* System,
    const TArray<FRTPSGrassFireEffectGroup>& Effects )
{
    UpdateEffectComponents(
        World,
        System,
        Effects,
        FarComponents,
        []( const FRTPSGrassFireEffectGroup& Effect )
        {
            return !Effect.Location.ContainsNaN() &&
                Effect.BurningCellCount > 0;
        },
        [this]( UNiagaraComponent& Component, const FRTPSGrassFireEffectGroup& Effect )
        {
            if( !Component.ComponentHasTag( TEXT( "DistantVegetationFire" ) ) )
            {
                Component.ComponentTags.Add( TEXT( "DistantVegetationFire" ) );

                Component.SetEmitterEnable( TEXT( "Embers" ), false );
                Component.SetVariableFloat( TEXT( "User.FireIntensity" ), 0.4f );
            }

            const double Scale = FMath::Clamp(
                FMath::Sqrt( static_cast< double >( Effect.BurningCellCount ) ),
                1.0,
                4.0
            );

            if( VisualMode == ERTPSGrassFireVisualMode::ScaledFlameSize )
            {
                Component.SetWorldScale3D( FVector( Scale, Scale, FMath::Sqrt( Scale ) ) );

                Component.SetVariableVec3(
                    TEXT( "User.FireSpawnAreaScale" ),
                    FVector::OneVector
                );
            }
            else
            {
                Component.SetWorldScale3D( FVector::OneVector );

                Component.SetVariableVec3(
                    TEXT( "User.FireSpawnAreaScale" ),
                    FVector( Scale, Scale, 1.0 )
                );
            }

            Component.SetVariableVec3(
                TEXT( "User.WindVelocity" ),
                WindVelocity
            );
        }
    );
}

#pragma endregion
