#include "BossEncounter/RTPSBossHUD.h"

#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Engine/World.h"
#include "TimerManager.h"

namespace
{
    using A = URTPSCombatAttributes;
    TArray<FGameplayAttribute> ObservedStats(bool bPlayer)
    {
        TArray<FGameplayAttribute> Result = {A::GetHealthAttribute(), A::GetMaxHealthAttribute()};
        if (bPlayer)
            Result.Append({A::GetManaAttribute(), A::GetMaxManaAttribute(), A::GetStaminaAttribute(), A::GetMaxStaminaAttribute()});
        else
            Result.Append({A::GetPoiseAttribute(), A::GetMaxPoiseAttribute()});
        return Result;
    }

}

void URTPSBossHUDModel::Loadout(bool bEquipped, int32 Count)
{
    Publish(TEXT("Equipment"), true, bEquipped ? TEXT("한손검") : TEXT("맨손"));
    Publish(TEXT("Item"), true, FString::Printf(TEXT("회복약   × %d"), Count), Count);
}

void URTPSBossHUDModel::Start(ARTPSBossPlayerController& PC, ARTPSHero& Player, ARTPSAshKnight& Boss)
{
    Hero = &Player;
    Knight = &Boss;
    for (bool bPlayer : {true, false})
    {
        auto* ASC = bPlayer ? Player.Combat.Get() : Boss.Combat.Get();
        for (const auto& Stat : ObservedStats(bPlayer))
            ASC->GetGameplayAttributeValueChangeDelegate(Stat).AddUObject(this, &ThisClass::StatChanged);
        ASC->RegisterGenericGameplayTagEvent().AddUObject(this, &ThisClass::TagChanged);
        ASC->OnHealthDamage.AddUObject(this, &ThisClass::Damage, bPlayer);
    }
    PC.OnLockChanged.AddUObject(this, &ThisClass::Lock);
    auto* State=PC.GetWorld()->GetGameState<ARTPSBossGameState>();
    State->OnDuelEnded.AddUObject(this, &ThisClass::Outcome);
    State->OnPhaseChanged.AddUObject(this, &ThisClass::PhaseChanged);

    Resources();
    Status();
    Lock(PC.LockTarget.IsValid());
    Loadout(!PC.Inventory->Bag().MainHand.IsNone(), PC.Inventory->Potions());
    Publish(TEXT("Hotbar1"),true);
    Publish(TEXT("Hotbar2"),true);
    PhaseChanged(State->BossPhase);
    Publish(TEXT("CombatLog"), false);
    Publish(TEXT("Notification"), false);
    UpdateNumbers();
    Advance();
    PC.GetWorldTimerManager().SetTimer(Clock, this, &ThisClass::Advance, .1f, true);
}

void URTPSBossHUDModel::Stop()
{
    auto* PC = CastChecked<ARTPSBossPlayerController>(GetOuter());
    PC->OnLockChanged.RemoveAll(this);
    if (auto* World = PC->GetWorld())
    {
        World->GetTimerManager().ClearTimer(Clock);
        if (auto* State = World->GetGameState<ARTPSBossGameState>())
        {
            State->OnDuelEnded.RemoveAll(this);
            State->OnPhaseChanged.RemoveAll(this);
        }
    }
    for (bool bPlayer : {true, false})
    {
        auto* ASC = bPlayer ? (Hero.IsValid() ? Hero->Combat.Get() : nullptr)
                            : (Knight.IsValid() ? Knight->Combat.Get() : nullptr);
        if (!IsValid(ASC)) continue;
        for (const auto& Stat : ObservedStats(bPlayer))
            ASC->GetGameplayAttributeValueChangeDelegate(Stat).RemoveAll(this);
        ASC->RegisterGenericGameplayTagEvent().RemoveAll(this);
        ASC->OnHealthDamage.RemoveAll(this);
    }
    Changed.Clear();
}

void URTPSBossHUDModel::PhaseChanged(int32 Phase)
{
    if (!bEnded) Publish(TEXT("Objective"),true,Phase==2 ? TEXT("2페이즈  ·  화염 대검") :
        TEXT("잿빛 기사를 쓰러뜨리세요"),Phase);
}

void URTPSBossHUDModel::Publish(FName Id, bool bShow, FString Text, float Value, float Maximum)
{
    auto* Existing = Values.Find(Id);
    if (Existing && Existing->bShown == bShow && Existing->Text == Text &&
        Existing->Value == Value && Existing->Maximum == Maximum) return;
    auto& Row = Values.FindOrAdd(Id);
    Row.Text = MoveTemp(Text);
    Row.Value = Value;
    Row.Maximum = Maximum;
    Row.bShown = bShow;
    Row.Fraction = Maximum > 0 ? FMath::Clamp(Value / Maximum, 0.f, 1.f) : 0;
    Changed.Broadcast(Id);
}

void URTPSBossHUDModel::StatChanged(const FOnAttributeChangeData&)
{
    Resources();
}

void URTPSBossHUDModel::Resources()
{
    if (!Hero.IsValid() || !Knight.IsValid()) return;
    const auto* H = Hero->Attributes.Get();
    const auto* K = Knight->Attributes.Get();
    auto Meter = [this](FName Id, float Value, float Max)
    {
        Publish(Id, true, FString::Printf(TEXT("%d  /  %d"), FMath::CeilToInt(Value), FMath::CeilToInt(Max)), Value, Max);
    };
    Meter(TEXT("HeroHP"), H->GetHealth(), H->GetMaxHealth());
    Meter(TEXT("HeroMP"), H->GetMana(), H->GetMaxMana());
    Meter(TEXT("Stamina"), H->GetStamina(), H->GetMaxStamina());
    Meter(TEXT("BossHP"), K->GetHealth(), K->GetMaxHealth());
    Meter(TEXT("BossPoise"), K->GetPoise(), K->GetMaxPoise());
}

void URTPSBossHUDModel::TagChanged(FGameplayTag, int32)
{
    Status();
}

void URTPSBossHUDModel::Status()
{
    if (!Hero.IsValid() || !Knight.IsValid()) return;
    const auto& H = *Hero->Combat;
    const auto& K = *Knight->Combat;
    TArray<FString> Active;
    if (H.IsGuarding()) Active.Add(TEXT("가드"));
    if (H.IsGuardBroken()) Active.Add(TEXT("가드 붕괴"));
    if (H.IsStaggered()) Active.Add(TEXT("경직"));
    if (H.IsInvulnerable()) Active.Add(TEXT("무적"));
    if (H.HasCounter()) Active.Add(TEXT("반격 가능"));
    if (K.IsStaggered()) Active.Add(TEXT("기사 경직"));
    const auto* Old = Values.Find(TEXT("Effects"));
    if (!bEnded && Old)
    {
        for (const FString& Effect : Active)
        {
            if (Effect == TEXT("가드") || Effect == TEXT("무적")) continue;
            if (Old->Text.Contains(Effect)) continue;
            NoticeUntil = Hero->GetWorld()->GetTimeSeconds() + .85;
            Publish(TEXT("Notification"), true, Effect);
            break;
        }
    }
    Publish(TEXT("Effects"), !Active.IsEmpty(), FString::Join(Active, TEXT("   ·   ")), Active.Num());
}

void URTPSBossHUDModel::Lock(bool bActive)
{
    Publish(TEXT("LockOn"), bActive && !bEnded);
}

void URTPSBossHUDModel::Outcome(bool bWon)
{
    bEnded = true;
    Lock(false);
    Publish(TEXT("Objective"), true, bWon ? TEXT("잿빛 기사 토벌 완료") : TEXT("전투 종료"));
    Publish(TEXT("Notification"), false);
}

void URTPSBossHUDModel::Damage(float Amount, bool bPlayer)
{
    if (!Hero.IsValid() || !Knight.IsValid()) return;
    const auto* Target = bPlayer ? static_cast<ARTPSCombatCharacter*>(Hero.Get()) : Knight.Get();
    const auto Now = Target->GetWorld()->GetTimeSeconds();
    if (Hits.Num() >= NumberLimit) Hits.RemoveAt(0);
    Hits.Add({Target->GetActorLocation() + FVector(0,0,bPlayer ? 85 : 145), Amount, Now, bPlayer});
    UpdateNumbers();
    if (History.Num() >= 3) History.RemoveAt(0);
    History.Add(FString::Printf(TEXT("%s    −%d HP"), bPlayer ? TEXT("나") : TEXT("잿빛 기사"), FMath::CeilToInt(Amount)));
    Publish(TEXT("CombatLog"), true, FString::Join(History, TEXT("\n")), ++LogCount);
}

void URTPSBossHUDModel::UpdateNumbers()
{
    Publish(TEXT("DamageNumbers"), !Hits.IsEmpty(), {}, Hits.Num());
}

void URTPSBossHUDModel::Advance()
{
    auto* World = GetOuter()->GetWorld();
    if (!World) return;
    const double Now = World->GetTimeSeconds();
    if (Hits.RemoveAll([Now](const auto& Hit){ return Now - Hit.Time >= NumberLife; })) UpdateNumbers();
    if (NoticeUntil && Now >= NoticeUntil)
    {
        NoticeUntil = 0;
        Publish(TEXT("Notification"), false);
    }
    // MPC_Wind has no gameplay change delegate. Sample the same vector as the fire simulation.
    const auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>();
    const FVector Wind = Grid ? Grid->GetFireWind() : FVector::ZeroVector;
    const float Speed = Wind.Size2D();
    const int32 Degrees = FMath::RoundToInt(FRotator::ClampAxis(Wind.Rotation().Yaw)) % 360;
    Publish(TEXT("Wind"), true, Speed < .001f ? TEXT("무풍") :
        FString::Printf(TEXT("%03d°   ×%.1f"), Degrees, Speed), Degrees, Speed);
}
