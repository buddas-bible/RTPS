#include "BossEncounter/RTPSCombatEffects.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "GameFramework/CharacterMovementComponent.h"

URTPSRollCost::URTPSRollCost()
{
    DurationPolicy = EGameplayEffectDurationType::Instant;
    auto& Cost = Modifiers.AddDefaulted_GetRef();
    Cost.Attribute = URTPSCombatAttributes::GetStaminaAttribute();
    Cost.ModifierOp = EGameplayModOp::Additive;
    Cost.ModifierMagnitude = FScalableFloat(-20.f);
}

URTPSRollAbility::URTPSRollAbility()
{
    InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
    NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
    CostGameplayEffectClass = URTPSRollCost::StaticClass();
}

void URTPSRollAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
    const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
    auto* Hero = Cast<ARTPSHero>(ActorInfo->AvatarActor.Get());
    if (!Hero || !Hero->Combat->CanAct() || Hero->bRolling || !Hero->GetCharacterMovement()->IsMovingOnGround()
        || !CommitAbility(Handle, ActorInfo, ActivationInfo))
    {
        EndAbility(Handle, ActorInfo, ActivationInfo, false, true);
        return;
    }
    Hero->BeginRoll(Hero->RollDirection.IsNearlyZero() ? Hero->GetActorForwardVector() : Hero->RollDirection);
    Hero->Combat->GrantInvulnerability(FMath::Min(0.35f, Hero->RollDuration));
    EndAbility(Handle, ActorInfo, ActivationInfo, false, false);
}
