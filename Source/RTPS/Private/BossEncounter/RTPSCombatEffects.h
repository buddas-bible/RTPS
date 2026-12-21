#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "GameplayEffect.h"
#include "RTPSCombatEffects.generated.h"

UCLASS()
class URTPSCombatDelta : public UGameplayEffect
{
    GENERATED_BODY()
public:
    URTPSCombatDelta();
};

UCLASS()
class URTPSCombatTimedState : public UGameplayEffect
{
    GENERATED_BODY()
public:
    URTPSCombatTimedState();
};

UCLASS()
class URTPSRollCost : public UGameplayEffect
{
    GENERATED_BODY()
public:
    URTPSRollCost();
};

UCLASS()
class URTPSRollAbility : public UGameplayAbility
{
    GENERATED_BODY()
public:
    URTPSRollAbility();
    virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
        const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
};
