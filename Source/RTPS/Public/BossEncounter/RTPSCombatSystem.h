#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "BossEncounter/RTPSStrike.h"
#include "GameFramework/DamageType.h"
#include "RTPSCombatSystem.generated.h"

class ARTPSCombatCharacter;
class URTPSCombatAttributes;

UENUM(BlueprintType)
enum class ERTPSDamageKind : uint8
{
    Weapon, Fire
};

UENUM(BlueprintType)
enum class ERTPSActionCost : uint8
{
    Attack, Guard, Special
};

UCLASS()
class RTPS_API URTPSFireDamageType : public UDamageType
{
    GENERATED_BODY()
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FRTPSCombatStateEvent);

/** One ASC per combatant. Both owner and avatar are the character in this solo encounter. */
UCLASS()
class RTPS_API URTPSCombatSystem : public UAbilitySystemComponent
{
    GENERATED_BODY()
public:
    DECLARE_MULTICAST_DELEGATE_OneParam(FHealthDamage, float);
    FHealthDamage OnHealthDamage;

    void InitializeCombat(ARTPSCombatCharacter* Character);
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(BlueprintAssignable, Category="Combat")
    FRTPSCombatStateEvent OnDied;
    UPROPERTY(BlueprintAssignable, Category="Combat")
    FRTPSCombatStateEvent OnStaggered;

    UFUNCTION(BlueprintPure, Category="Combat")
    bool IsDead() const;
    UFUNCTION(BlueprintPure, Category="Combat")
    bool IsStaggered() const;
    UFUNCTION(BlueprintPure, Category="Combat")
    bool IsInvulnerable() const;
    UFUNCTION(BlueprintPure, Category="Combat")
    bool CanAct() const;

    /** Returns true when health or poise changed, including poise-only hits. */
    UFUNCTION(BlueprintCallable, Category="Combat")
    bool ApplyHit(ARTPSCombatCharacter* Source, ERTPSDamageKind Kind, float Damage, float PoiseDamage, int32 AttackId = 0);

    UFUNCTION(BlueprintCallable, Category="Combat")
    bool Restore(float Health, float Mana);

    UFUNCTION(BlueprintCallable, Category="Combat")
    bool TryPayAction(ERTPSActionCost Action);

    UFUNCTION(BlueprintCallable, Category="Combat")
    void GrantInvulnerability(float Seconds);

    bool PaySprint(float Seconds);
    bool SpendStamina(float Amount);
    void SetGuard(bool bActive);
    void BeginDodge();
    bool ConsumeCounter();
    bool ReceiveStrike(ARTPSCombatCharacter& Source, ERTPSStrike Type, int32 AttackId, bool bCounter, bool bParryable);

    UFUNCTION(BlueprintPure, Category="Combat")
    bool IsGuarding() const;
    UFUNCTION(BlueprintPure, Category="Combat")
    bool IsGuardBroken() const;
    UFUNCTION(BlueprintPure, Category="Combat")
    bool HasCounter() const;
    UPROPERTY(BlueprintReadOnly, Category="Combat") ERTPSDefense LastDefense = ERTPSDefense::None;
    UPROPERTY(BlueprintReadOnly, Category="Combat") int32 ResolvedStrikes = 0;
    UPROPERTY(BlueprintReadOnly, Category="Combat") float DefenseAge = 0;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat", meta=(ClampMin="0"))
    float StaminaDelay = 1.f;
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat", meta=(ClampMin="1"))
    float StaminaPerSecond = 40.f;
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Combat", meta=(ClampMin="0.05"))
    float StaggerDuration = 0.8f;

private:
    UPROPERTY(Transient)
    TObjectPtr<URTPSCombatAttributes> Stats;

    void ApplyDelta(URTPSCombatSystem* Source, float Health, float Mana, float Stamina, float Poise);
    void TimedState(FGameplayTag Tag, float Seconds);
    void HealthChanged(const FOnAttributeChangeData& Change);
    void StaminaChanged(const FOnAttributeChangeData& Change);
    void PoiseChanged(const FOnAttributeChangeData& Change);
    void StaggerChanged(FGameplayTag Tag, int32 Count);
    void RecoverStamina();
    double GuardStart = -1;
    double RollStart = -1;
    FTimerHandle RegenTimer;
};
