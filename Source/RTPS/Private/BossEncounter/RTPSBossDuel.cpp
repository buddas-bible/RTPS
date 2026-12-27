#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Game/RTPSRuntimeTest.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Engine/Canvas.h"

void ARTPSDuelHUD::DrawHUD()
{
    Super::DrawHUD();
    const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!Canvas || !State) return;
    if (State->bTransitioning)
    {
        DrawRect(FLinearColor::Black,0,0,Canvas->SizeX,Canvas->SizeY*.055f);
        DrawRect(FLinearColor::Black,0,Canvas->SizeY*.945f,Canvas->SizeX,Canvas->SizeY*.055f);
        DrawText(TEXT("[ Enter ]   Skip"),FLinearColor::White,Canvas->SizeX*.84f,Canvas->SizeY*.96f);
        return;
    }
}

void ARTPSBossGameMode::QueueStrike(ARTPSCombatCharacter* Source, ARTPSCombatCharacter* Target, int32 AttackId)
{
    Strikes.Add({Source, Target, AttackId, Source->Blade->Strike, Source->Blade->bCounter, Source->Blade->bParryable});
}

void ARTPSBossGameMode::CancelKnightStrikes()
{
    Strikes.RemoveAll([](const FStrike& Hit) { return Cast<ARTPSAshKnight>(Hit.Source.Get())!=nullptr; });
}

void ARTPSBossGameMode::CheckFireContact(ARTPSCombatCharacter& Target, double& NextHit)
{
    const double Now = GetWorld()->GetTimeSeconds();
    if (Now < NextHit || FireDamage <= 0 || !Target.CanBeDamaged() || Target.Combat->IsInvulnerable()) return;
    const auto* Movement = Target.GetCharacterMovement();
    const auto& Floor = Movement->CurrentFloor;
    if (!Movement->IsMovingOnGround() || !Floor.IsWalkableFloor()) return;

    // Use the capsule centre in XY, not a sweep impact that can lie across a cell edge.
    const FVector Feet = Movement->GetActorFeetLocation();
    const FVector Surface(Feet.X, Feet.Y, Floor.HitResult.ImpactPoint.Z);
    auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>();
    if (!Grid || FMath::Abs(Feet.Z - Surface.Z) > FireHeightTolerance ||
        !Grid->IsBurningAtSurface(Surface, FireHeightTolerance)) return;

    const float Before = Target.Attributes->GetHealth();
    if (!Target.Combat->ApplyHit(nullptr, ERTPSDamageKind::Fire, FireDamage, 0.f)) return;
    // One clock per combatant. Crossing cells or a long frame must not stack ticks.
    NextHit = Now + FMath::Max(.05f, FireInterval);
    if (!RTPSRuntimeTest::Directory().IsEmpty())
        RTPSRuntimeTest::Emit(TEXT("meadow_fire_hit"), {
            {TEXT("attempt_id"), GetGameState<ARTPSBossGameState>()->AttemptId.ToString()},
            {TEXT("target"), Target.GetName()}, {TEXT("seconds"), LexToString(Now)},
            {TEXT("cell"), Grid->CellCoordinates(Surface).ToString()},
            {TEXT("before"), LexToString(Before)}, {TEXT("after"), LexToString(Target.Attributes->GetHealth())}});
}

void ARTPSBossGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* State = GetGameState<ARTPSBossGameState>();
    if (!State || !State->bEncounterReady || State->bTransitioning || State->Result != ERTPSDuelResult::Fighting) return;
    auto* Hero = Cast<ARTPSHero>(UGameplayStatics::GetPlayerPawn(this, 0));
    auto* Knight = State->AshKnight.Get();
    if (!IsValid(Hero) || !IsValid(Knight)) return;

    if (State->bInCombat && State->CombatStart<0)
    {
        State->CombatStart=GetWorld()->GetTimeSeconds();
        RTPSRuntimeTest::Emit(TEXT("combat_start"),{{TEXT("attempt_id"),State->AttemptId.ToString()},
            {TEXT("seconds"),LexToString(State->CombatStart)}});
    }

    // Reject stale hits before the batch, but retain simultaneous lethal trades inside the batch.
    if (Hero->Combat->IsDead() || Knight->Combat->IsDead() || State->bTransitioning) Strikes.Reset();
    else if (Knight->Combat->IsStaggered()) CancelKnightStrikes();
    for (const FStrike& Strike : Strikes)
    {
        auto* Victim = Strike.Target.Get();
        auto* Source = Strike.Source.Get();
        if (!Source || !Victim) continue;
        State->bInCombat = true;
        if (Victim->Combat->ReceiveStrike(*Source, Strike.Type, Strike.AttackId, Strike.bCounter, Strike.bParryable))
        {
            ++Source->Blade->DamageEvents;
            if (Strike.Type==ERTPSStrike::Shoulder && !Victim->Combat->IsDead())
                Victim->LaunchCharacter(Source->GetActorForwardVector()*440+FVector(0,0,135),true,true);
        }
    }
    Strikes.Reset();

    if (State->bInCombat && !State->bLayoutEditing && !State->bTransitioning &&
        !Hero->Combat->IsDead() && !Knight->Combat->IsDead())
    {
        CheckFireContact(*Hero, NextHeroFireHit);
        CheckFireContact(*Knight, NextKnightFireHit);
    }

    if (Hero->Combat->IsDead() || Knight->Combat->IsDead())
    {
        const bool Lost = Hero->Combat->IsDead();
        State->Result = Lost ? ERTPSDuelResult::Defeat : ERTPSDuelResult::Victory;
        State->bInCombat = false;
        auto& Summary=State->Summary;
        const double End=GetWorld()->GetTimeSeconds();
        Summary.Seconds=State->CombatStart<0 ? 0 : float(End-State->CombatStart);
        auto* PC=CastChecked<ARTPSBossPlayerController>(Hero->GetController());
        PC->Reviewing.Invalidate();
        PC->bEnding=false;
        PC->ClaimState=EMeadowClaim::Ready;
        if (PC->MeadowHUD)
        {
            if (PC->MeadowHUD->IsClickMode()) PC->MeadowHUD->SetClickMode(false);
            PC->MeadowHUD->SetVisibility(ESlateVisibility::HitTestInvisible);
        }
        // Settle before starting the skippable shot. Never award from a playback callback.
        if (!Lost)
        {
            Summary.Loot={{FMeadowItem::Potion.Id,3},{FMeadowItem::Seal.Id,1}};
            if (!PC->Inventory->RecordVictory(Summary)) PC->ClaimState=EMeadowClaim::SaveFailed;
        }
        Knight->Patterns->Stop(Lost ? TEXT("player_dead") : TEXT("knight_dead"));
        ++State->Decisions;
        if (Lost) State->OnDuelEnded.Broadcast(false);
        Hero->InterruptActions();
        Knight->InterruptActions();
        if (!Lost) Director->Victory();
        RTPSRuntimeTest::Emit(TEXT("duel_end"), {{TEXT("attempt_id"), State->AttemptId.ToString()},
            {TEXT("seconds"),LexToString(End)},{TEXT("hero"),Hero->GetName()},
            {TEXT("result"), Lost ? TEXT("defeat") : TEXT("victory")}});
        return;
    }

    Knight->Patterns->Advance(DeltaSeconds);
}

bool ARTPSAshKnight::Attack(bool bSmash)
{
    return Blade->StartSwing(bSmash ? ERTPSStrike::Smash : ERTPSStrike::Cleave);
}

void ARTPSBossGameMode::Retry()
{
    auto* State = GetGameState<ARTPSBossGameState>();
    if (bRestarting || !State || State->bTransitioning || State->Result == ERTPSDuelResult::Fighting) return;
    if (State->Result==ERTPSDuelResult::Victory)
    {
        auto* PC=CastChecked<ARTPSBossPlayerController>(UGameplayStatics::GetPlayerController(this,0));
        if (!PC->Inventory->RecordVictory(State->Summary)) { PC->ClaimState=EMeadowClaim::SaveFailed; return; }
    }
    bRestarting = true;
    UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this, true)), true);
}
