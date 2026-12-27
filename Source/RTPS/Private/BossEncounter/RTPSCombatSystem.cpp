#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatEffects.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NativeGameplayTags.h"
#include "TimerManager.h"

namespace MeadowCombat
{
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Dead, "RTPS.State.Dead");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Staggered, "RTPS.State.Staggered");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Invulnerable, "RTPS.State.Invulnerable");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Guarding, "RTPS.State.Guarding");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Broken, "RTPS.State.GuardBroken");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Counter, "RTPS.State.CounterReady");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Health, "RTPS.Delta.Health");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Mana, "RTPS.Delta.Mana");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Stamina, "RTPS.Delta.Stamina");
    UE_DEFINE_GAMEPLAY_TAG_STATIC(Poise, "RTPS.Delta.Poise");
    constexpr float RegenStep = 0.1f;
}

URTPSCombatDelta::URTPSCombatDelta()
{
    DurationPolicy = EGameplayEffectDurationType::Instant;
    auto Add = [this](FGameplayAttribute Attribute, FGameplayTag Tag)
    {
        FSetByCallerFloat Value;
        Value.DataTag = Tag;
        auto& Mod = Modifiers.AddDefaulted_GetRef();
        Mod.Attribute = Attribute;
        Mod.ModifierOp = EGameplayModOp::Additive;
        Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(Value);
    };
    Add(URTPSCombatAttributes::GetHealthAttribute(), MeadowCombat::Health);
    Add(URTPSCombatAttributes::GetManaAttribute(), MeadowCombat::Mana);
    Add(URTPSCombatAttributes::GetStaminaAttribute(), MeadowCombat::Stamina);
    Add(URTPSCombatAttributes::GetPoiseAttribute(), MeadowCombat::Poise);
}

URTPSCombatTimedState::URTPSCombatTimedState()
{
    DurationPolicy = EGameplayEffectDurationType::HasDuration;
    DurationMagnitude = FScalableFloat(1.f);
}

void URTPSCombatSystem::InitializeCombat(ARTPSCombatCharacter* Character)
{
    InitAbilityActorInfo(Character, Character);
    if (Stats) return;
    Stats = Character->Attributes;
    AddAttributeSetSubobject(Stats.Get());
    GetGameplayAttributeValueChangeDelegate(Stats->GetHealthAttribute()).AddUObject(this, &ThisClass::HealthChanged);
    GetGameplayAttributeValueChangeDelegate(Stats->GetStaminaAttribute()).AddUObject(this, &ThisClass::StaminaChanged);
    GetGameplayAttributeValueChangeDelegate(Stats->GetPoiseAttribute()).AddUObject(this, &ThisClass::PoiseChanged);
    RegisterGameplayTagEvent(MeadowCombat::Staggered).AddUObject(this, &ThisClass::StaggerChanged);
    if (Character->HasAuthority() && Character->IsA<ARTPSHero>())
    {
        GiveAbility(FGameplayAbilitySpec(URTPSRollAbility::StaticClass(), 1));
    }
}

void URTPSCombatSystem::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(RegenTimer);
    Super::EndPlay(Reason);
}

bool URTPSCombatSystem::IsDead() const { return HasMatchingGameplayTag(MeadowCombat::Dead); }
bool URTPSCombatSystem::IsStaggered() const { return HasMatchingGameplayTag(MeadowCombat::Staggered); }
bool URTPSCombatSystem::IsInvulnerable() const { return HasMatchingGameplayTag(MeadowCombat::Invulnerable); }
bool URTPSCombatSystem::CanAct() const { return Stats && !IsDead() && !IsStaggered() && !IsGuardBroken(); }
bool URTPSCombatSystem::IsGuarding() const { return HasMatchingGameplayTag(MeadowCombat::Guarding); }
bool URTPSCombatSystem::IsGuardBroken() const { return HasMatchingGameplayTag(MeadowCombat::Broken); }
bool URTPSCombatSystem::HasCounter() const { return HasMatchingGameplayTag(MeadowCombat::Counter); }

bool URTPSCombatSystem::SpendStamina(float Amount)
{
    if (!CanAct() || !FMath::IsFinite(Amount) || Amount <= 0 || Stats->GetStamina() < Amount) return false;
    ApplyDelta(this, 0, 0, -Amount, 0);
    return true;
}

void URTPSCombatSystem::SetGuard(bool bActive)
{
    if (IsGuarding() == bActive) return;
    if (!bActive) RemoveLooseGameplayTag(MeadowCombat::Guarding);
    else if (CanAct() && Stats->GetStamina() > 0)
    {
        GuardStart = GetWorld()->GetTimeSeconds();
        AddLooseGameplayTag(MeadowCombat::Guarding);
    }
}

void URTPSCombatSystem::BeginDodge()
{
    RollStart = GetWorld()->GetTimeSeconds();
}

bool URTPSCombatSystem::ConsumeCounter()
{
    if (!HasCounter()) return false;
    RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(MeadowCombat::Counter));
    return true;
}

bool URTPSCombatSystem::ReceiveStrike(ARTPSCombatCharacter& Source, ERTPSStrike Type, int32 AttackId, bool bCounter, bool bParryable)
{
    if (!Stats || IsDead()) return false;
    auto* Target = CastChecked<ARTPSCombatCharacter>(GetAvatarActor());
    const auto* Hero = Cast<ARTPSHero>(Target);
    const auto Spec = RTPSStrike::Get(Type);
    const double Now = GetWorld()->GetTimeSeconds();
    const FVector Incoming = (Source.GetActorLocation() - Target->GetActorLocation()).GetSafeNormal2D();
    const float Facing = FVector::DotProduct(Target->GetActorForwardVector(), Incoming);
    DefenseAge = IsInvulnerable() ? Now - RollStart : IsGuarding() ? Now - GuardStart : -1;
    LastDefense = RTPSStrike::Defend(IsInvulnerable(), Hero && Hero->bRolling, DefenseAge,
        IsGuarding(), Facing, DefenseAge, bParryable, Stats->GetStamina());
    ++ResolvedStrikes;
    if (Hero && Source.IsA<ARTPSAshKnight>() &&
        (LastDefense==ERTPSDefense::PerfectDodge || LastDefense==ERTPSDefense::Dodge))
        if (auto* State=GetWorld()->GetGameState<ARTPSBossGameState>(); State && State->Result==ERTPSDuelResult::Fighting)
            ++State->Summary.Dodges;
    if (!RTPSRuntimeTest::Directory().IsEmpty())
    {
        const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
        RTPSRuntimeTest::Emit(TEXT("strike_resolved"), {
            {TEXT("attempt_id"), State ? State->AttemptId.ToString() : FString()},
            {TEXT("attack_id"), LexToString(AttackId)},
            {TEXT("defense"), UEnum::GetValueAsString(LastDefense)},
            {TEXT("strike"), UEnum::GetValueAsString(Type)}, {TEXT("age"), LexToString(DefenseAge)}});
    }
    switch (LastDefense)
    {
    case ERTPSDefense::PerfectDodge:
        TimedState(MeadowCombat::Counter, RTPSStrike::CounterWindow);
        break;
    case ERTPSDefense::Parry:
        Source.Combat->ApplyHit(Target, ERTPSDamageKind::Weapon, 0, Source.Attributes->GetMaxPoise(), AttackId);
        break;
    case ERTPSDefense::Guard:
        SpendStamina(RTPSStrike::GuardCost);
        break;
    case ERTPSDefense::GuardBreak:
        ApplyDelta(this, 0, 0, -Stats->GetStamina(), 0);
        SetGuard(false);
        TimedState(MeadowCombat::Broken, RTPSStrike::BreakDuration);
        CancelAllAbilities();
        Target->InterruptActions();
        break;
    case ERTPSDefense::Hit:
        return ApplyHit(&Source, RTPSStrike::Flame(Type) ? ERTPSDamageKind::Fire : ERTPSDamageKind::Weapon, Spec.Damage + (bCounter ? 14 : 0),
            Spec.Poise + (bCounter ? 25 : 0), AttackId);
    default: break;
    }
    return false;
}

void URTPSCombatSystem::ApplyDelta(URTPSCombatSystem* Source, float Health, float Mana, float Stamina, float Poise)
{
    const auto Spec = Source->MakeOutgoingSpec(URTPSCombatDelta::StaticClass(), 1.f, Source->MakeEffectContext());
    Spec.Data->SetSetByCallerMagnitude(MeadowCombat::Health, Health);
    Spec.Data->SetSetByCallerMagnitude(MeadowCombat::Mana, Mana);
    Spec.Data->SetSetByCallerMagnitude(MeadowCombat::Stamina, Stamina);
    Spec.Data->SetSetByCallerMagnitude(MeadowCombat::Poise, Poise);
    ApplyGameplayEffectSpecToSelf(*Spec.Data);
}

void URTPSCombatSystem::TimedState(FGameplayTag Tag, float Seconds)
{
    if (!Stats || IsDead() || !FMath::IsFinite(Seconds) || Seconds <= 0.f) return;
    const auto Spec = MakeOutgoingSpec(URTPSCombatTimedState::StaticClass(), 1.f, MakeEffectContext());
    Spec.Data->DynamicGrantedTags.AddTag(Tag);
    Spec.Data->SetDuration(Seconds, true);
    ApplyGameplayEffectSpecToSelf(*Spec.Data);
}

void URTPSCombatSystem::GrantInvulnerability(float Seconds)
{
    TimedState(MeadowCombat::Invulnerable, Seconds);
}

bool URTPSCombatSystem::ApplyHit(ARTPSCombatCharacter* Source, ERTPSDamageKind Kind, float Damage, float PoiseDamage, int32 AttackId)
{
    if (const auto* State=GetWorld()->GetGameState<ARTPSBossGameState>(); State && State->bTransitioning) return false;
    if (!Stats || IsDead() || IsInvulnerable() || !FMath::IsFinite(Damage) || !FMath::IsFinite(PoiseDamage)
        || Damage < 0.f || PoiseDamage < 0.f) return false;
    // A source-less fire hit gets no attack bonus. Poise-only hits never touch HP.
    const float Attack = IsValid(Source) ? Source->Attributes->GetAttackBonus() : 0.f;
    const float Loss = Damage > 0.f ? FMath::Max(0.f, Damage + Attack - Stats->GetDefenseBonus()) : 0.f;
    const float Before = Stats->GetHealth();
    const float OldPoise = Stats->GetPoise();
    if (Loss == 0.f && (PoiseDamage == 0.f || OldPoise == 0.f)) return false;
    ApplyDelta(IsValid(Source) ? Source->Combat.Get() : this, -Loss, 0.f, 0.f, -PoiseDamage);
    if (Before == Stats->GetHealth() && OldPoise == Stats->GetPoise()) return false;
    if (Before > Stats->GetHealth()) OnHealthDamage.Broadcast(Before - Stats->GetHealth());
    // A normal hit interrupts a committed hero action without inflicting a full poise break.
    // The knight has armor while swinging and is stopped by a parry or depleted poise.
    const bool bGroundFire = !Source && Kind == ERTPSDamageKind::Fire;
    if (!bGroundFire && Before > Stats->GetHealth() && CanAct() && GetAvatarActor()->IsA<ARTPSHero>())
        CastChecked<ARTPSCombatCharacter>(GetAvatarActor())->InterruptActions();
    if (!RTPSRuntimeTest::Directory().IsEmpty())
    {
        auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
        RTPSRuntimeTest::Emit(TEXT("damage_applied"), {
            {TEXT("attempt_id"), State ? State->AttemptId.ToString() : FString()},
            {TEXT("attack_id"), LexToString(AttackId)},
            {TEXT("target"), GetNameSafe(GetAvatarActor())},
            {TEXT("kind"), Kind == ERTPSDamageKind::Fire ? TEXT("fire") : TEXT("weapon")},
            {TEXT("health_loss"), LexToString(Before - Stats->GetHealth())},
            {TEXT("poise_loss"), LexToString(OldPoise - Stats->GetPoise())}
        });
    }
    return true;
}

bool URTPSCombatSystem::Restore(float Health, float Mana)
{
    if (!Stats || IsDead() || !FMath::IsFinite(Health) || !FMath::IsFinite(Mana) || Health < 0 || Mana < 0) return false;
    const float HP = Stats->GetHealth();
    const float MP = Stats->GetMana();
    ApplyDelta(this, Health, Mana, 0.f, 0.f);
    return HP != Stats->GetHealth() || MP != Stats->GetMana();
}

bool URTPSCombatSystem::TryPayAction(ERTPSActionCost Action)
{
    if (!CanAct()) return false;
    float Stamina = 0.f, Mana = 0.f;
    switch (Action)
    {
    case ERTPSActionCost::Attack: Stamina = 15.f; break;
    case ERTPSActionCost::Guard: Stamina = RTPSStrike::GuardCost; break;
    case ERTPSActionCost::Special: Mana = 25.f; break;
    default: return false;
    }
    if (Stats->GetStamina() < Stamina || Stats->GetMana() < Mana) return false;
    ApplyDelta(this, 0.f, -Mana, -Stamina, 0.f);
    return true;
}

bool URTPSCombatSystem::PaySprint(float Seconds)
{
    if (!CanAct() || Seconds <= 0.f || Stats->GetStamina() <= 0.f) return false;
    ApplyDelta(this, 0.f, 0.f, -12.f * Seconds, 0.f);
    return Stats->GetStamina() > 0.f;
}

void URTPSCombatSystem::StaminaChanged(const FOnAttributeChangeData& Change)
{
    if (Change.NewValue >= Change.OldValue || IsDead()) return;
    // Spending resets just this combatant's delay. No idle tick or stacked regeneration timers.
    GetWorld()->GetTimerManager().SetTimer(RegenTimer, this, &ThisClass::RecoverStamina,
        MeadowCombat::RegenStep, true, StaminaDelay + MeadowCombat::RegenStep);
}

void URTPSCombatSystem::RecoverStamina()
{
    if (CanAct() && !IsGuarding() && Stats->GetStamina() < Stats->GetMaxStamina())
    {
        ApplyDelta(this, 0.f, 0.f, StaminaPerSecond * MeadowCombat::RegenStep, 0.f);
    }
    if (IsDead() || Stats->GetStamina() >= Stats->GetMaxStamina())
        GetWorld()->GetTimerManager().ClearTimer(RegenTimer);
}

void URTPSCombatSystem::HealthChanged(const FOnAttributeChangeData& Change)
{
    if (Change.NewValue > 0.f || IsDead()) return;
    AddLooseGameplayTag(MeadowCombat::Dead);
    SetGuard(false);
    ConsumeCounter();
    RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(MeadowCombat::Broken));
    GetWorld()->GetTimerManager().ClearTimer(RegenTimer);
    CancelAllAbilities();
    RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(MeadowCombat::Staggered));
    RemoveActiveEffectsWithGrantedTags(FGameplayTagContainer(MeadowCombat::Invulnerable));
    auto* Character = CastChecked<ARTPSCombatCharacter>(GetAvatarActor());
    Character->InterruptActions();
    Character->GetCharacterMovement()->DisableMovement();
    OnDied.Broadcast();
}

void URTPSCombatSystem::PoiseChanged(const FOnAttributeChangeData& Change)
{
    if (Change.NewValue > 0.f || IsDead() || IsStaggered() || Stats->GetHealth() <= 0.f) return;
    TimedState(MeadowCombat::Staggered, StaggerDuration);
}

void URTPSCombatSystem::StaggerChanged(FGameplayTag Tag, int32 Count)
{
    if (IsDead() || !Stats) return;
    if (Count > 0)
    {
        CancelAllAbilities();
        CastChecked<ARTPSCombatCharacter>(GetAvatarActor())->InterruptActions();
        OnStaggered.Broadcast();
    }
    else if (Stats->GetPoise() <= 0.f)
    {
        Stats->SetPoise(Stats->GetMaxPoise());
    }
}
