#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Game/RTPSRuntimeTest.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Engine/Canvas.h"

void ARTPSDuelHUD::DrawHUD()
{
    Super::DrawHUD();
    const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!Canvas || !State || State->Result == ERTPSDuelResult::Fighting) return;
    const bool Won = State->Result == ERTPSDuelResult::Victory;
    const float Y = Canvas->SizeY * .36f;
    const float Scale = FMath::Clamp(Canvas->SizeY / 900.f, .65f, 2.f);
    DrawRect(FLinearColor(.012f,.016f,.022f,.78f), 0, Y, Canvas->SizeX, 110 * Scale);
    auto Center = [&](const FString& Label, float Offset, float Size, FLinearColor Color)
    {
        float W, H;
        GetTextSize(Label, W, H, nullptr, Scale * Size);
        DrawText(Label, Color, (Canvas->SizeX-W)*.5f, Y + Offset*Scale - H*.5f, nullptr, Scale*Size);
    };
    Center(Won ? TEXT("VICTORY") : TEXT("DEFEAT"), 39, 2.7f,
        Won ? FLinearColor(1.f,.78f,.33f) : FLinearColor(1.f,.38f,.25f));
    Center(TEXT("[ R ]   Retry"), 83, 1.35f, FLinearColor::White);
}

void ARTPSBossGameMode::QueueStrike(ARTPSCombatCharacter* Source, ARTPSCombatCharacter* Target, int32 AttackId)
{
    Strikes.Add({Source, Target, AttackId, Source->Blade->Strike, Source->Blade->bCounter});
}

void ARTPSBossGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* State = GetGameState<ARTPSBossGameState>();
    if (!State || !State->bEncounterReady || State->Result != ERTPSDuelResult::Fighting) return;
    auto* Hero = Cast<ARTPSHero>(UGameplayStatics::GetPlayerPawn(this, 0));
    auto* Knight = State->AshKnight.Get();
    if (!IsValid(Hero) || !IsValid(Knight)) return;

    // Both blades finish sampling before damage. A lethal trade must not depend on tick order.
    for (const FStrike& Strike : Strikes)
    {
        auto* Victim = Strike.Target.Get();
        auto* Source = Strike.Source.Get();
        if (!Source || !Victim) continue;
        State->bInCombat = true;
        if (Victim->Combat->ReceiveStrike(*Source, Strike.Type, Strike.AttackId, Strike.bCounter))
        {
            ++Source->Blade->DamageEvents;
        }
    }
    Strikes.Reset();

    if (Hero->Combat->IsDead() || Knight->Combat->IsDead())
    {
        const bool Lost = Hero->Combat->IsDead();
        State->Result = Lost ? ERTPSDuelResult::Defeat : ERTPSDuelResult::Victory;
        State->bInCombat = false;
        ++State->Decisions;
        State->OnDuelEnded.Broadcast(!Lost);
        Hero->InterruptActions();
        Knight->InterruptActions();
        RTPSRuntimeTest::Emit(TEXT("duel_end"), {{TEXT("attempt_id"), State->AttemptId.ToString()},
            {TEXT("result"), Lost ? TEXT("defeat") : TEXT("victory")}});
        return;
    }

    // The knight holds the meadow until challenged. Face the attacker once at windup.
    const double Now = GetWorld()->GetTimeSeconds();
    if (Hero->Blade->AttackId != LastHeroSwing)
    {
        LastHeroSwing = Hero->Blade->AttackId;
        if (CounterAt == 0 && Knight->GetSquaredDistanceTo(Hero) <= FMath::Square(255.f))
        {
            State->bInCombat = true;
            CounterAt = Now + 0.55;
        }
    }
    if (CounterAt > 0 && Now >= CounterAt && !Knight->Blade->bAttacking &&
        Knight->GetSquaredDistanceTo(Hero) <= FMath::Square(255.f) && Knight->Combat->CanAct())
    {
        Knight->SetActorRotation((Hero->GetActorLocation() - Knight->GetActorLocation()).GetSafeNormal2D().Rotation());
        if (Knight->Attack(bNextSmash))
        {
            CounterAt = Now + 2.25;
            bNextSmash = !bNextSmash;
        }
    }
}

bool ARTPSAshKnight::Attack(bool bSmash)
{
    return Blade->StartSwing(bSmash ? ERTPSStrike::Smash : ERTPSStrike::Cleave);
}

void ARTPSBossGameMode::Retry()
{
    auto* State = GetGameState<ARTPSBossGameState>();
    if (bRestarting || !State || State->Result == ERTPSDuelResult::Fighting) return;
    bRestarting = true;
    UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this, true)), true);
}
