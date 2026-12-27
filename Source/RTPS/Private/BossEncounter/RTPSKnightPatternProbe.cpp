#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "TimerManager.h"

// Test fixtures only control starting distances, RNG and GAS requests. The real
// post-damage scheduler chooses and executes every pattern in the PIE world.
struct FRTPSPatternProbe
{
    using E=ERTPSStrike;
    using S=ERTPSPatternState;
    int32 Attempt=0;
    int32 Step=0;
    int32 Index=0;
    int32 Before=0;
    int32 Resolved=0;
    bool bSawFlight=false;
    bool bWasLocked=false;
    float FrozenYaw=0;
    double Deadline=0;
    double WaitUntil=0;
    uint64 Frame=0;
    FTimerHandle Timer;
    FTransform Origin;
    TArray<FString> Checks;

    void Finish(ARTPSBossGameMode& Mode,const TCHAR* Failure)
    {
        auto* State=Mode.GetGameState<ARTPSBossGameState>();
        RTPSRuntimeTest::Emit(TEXT("pattern_result"),{
            {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("case"),LexToString(Attempt)},
            {TEXT("result"),Failure ? TEXT("FAIL") : TEXT("PASS")},{TEXT("failedStep"),Failure?Failure:TEXT("")},
            {TEXT("step"),LexToString(Step)},{TEXT("checks"),FString::Join(Checks,TEXT(","))},
            {TEXT("phase"),LexToString(State->BossPhase)},{TEXT("changes"),LexToString(State->PhaseChanges)},
            {TEXT("stage"),UEnum::GetValueAsString(State->AshKnight->Patterns->Stage)}});
        Mode.GetWorldTimerManager().ClearTimer(Timer);
        if (!Failure && Attempt<3) Mode.Retry();
    }

    void Tick(ARTPSBossGameMode& Mode)
    {
        if (Frame==GFrameCounter) return;
        Frame=GFrameCounter;
        auto* State=Mode.GetGameState<ARTPSBossGameState>();
        auto* K=State->AshKnight.Get();
        auto& AI=*K->Patterns;
        auto* H=AI.Hero.Get();
        const double Now=Mode.GetWorld()->GetTimeSeconds();
        const auto HP=[&](){ return 100*K->Attributes->GetHealth()/K->Attributes->GetMaxHealth(); };
        auto Damage=[&](float Percent)
        {
            return K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,K->Attributes->GetMaxHealth()*Percent*.01f,0);
        };
        auto Place=[&](float Range)
        {
            K->GetCharacterMovement()->StopMovementImmediately();
            K->SetActorTransform(Origin,false,nullptr,ETeleportType::TeleportPhysics);
            H->GetCharacterMovement()->StopMovementImmediately();
            H->SetActorLocationAndRotation(Origin.GetLocation()+K->GetActorForwardVector()*Range,
                (-K->GetActorForwardVector()).Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
            H->Combat->Restore(100,0);
        };
        auto Snapshot=[&](const TCHAR* Name)
        {
            RTPSRuntimeTest::Emit(TEXT("pattern_checkpoint"),{
                {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("name"),Name},
                {TEXT("hp_percent"),LexToString(HP())},{TEXT("phase"),LexToString(State->BossPhase)},
                {TEXT("changes"),LexToString(State->PhaseChanges)},{TEXT("critical"),LexToString(AI.bCritical)},
                {TEXT("gusts"),LexToString(AI.GustCount)},{TEXT("chains"),LexToString(AI.ChainCount)},
                {TEXT("pending"),LexToString(AI.bPending)},{TEXT("queued"),LexToString(Mode.Strikes.Num())},
                {TEXT("seconds"),LexToString(Now)}});
        };
#define VERIFY_AI(Name,Expr) do { if (!(Expr)) return Finish(Mode,TEXT(Name)); Checks.Add(TEXT(Name)); } while(false)
        if (Now>Deadline) return Finish(Mode,TEXT("case_timeout"));
        const auto& Data=*AI.Definition;
        const auto& Set=*Data.PatternSet;
        static constexpr E Cases[]={E::Cleave,E::Smash,E::Shoulder,E::Thrust,E::KnightSpin,E::LeapSlam,
            E::FlameCleave,E::FlameSmash,E::DragRush};
        switch (Step)
        {
        case 0:
            VERIFY_AI("map",Mode.GetWorld()->GetMapName().EndsWith(TEXT("L_BossMeadow")) && Mode.GetNetMode()==NM_Standalone);
            VERIFY_AI("fresh",State->BossPhase==1 && !State->PhaseChanges && AI.Stage==S::Waiting && HP()==100);
            Origin=K->GetActorTransform();
            if (Attempt==1) Step=1;
            else if (Attempt==2) { VERIFY_AI("take_35",Damage(35)); Step=20; }
            else { VERIFY_AI("lethal_skip",Damage(110)); Step=23; }
            return;
        case 1:
        {
            const E Want=Cases[Index];
            const float Range=Want==E::Thrust || Want==E::LeapSlam || Want==E::DragRush ? 320 : 135;
            Place(Range);
            // Find a seed whose ordinary weighted draw covers the designated row.
            int32 Seed=1;
            for (;Seed<10000;++Seed)
            {
                FRandomStream R(Seed);
                const int32 Pick=Set.Choose(R,State->BossPhase,Range,0,AI.Previous);
                if (Pick>=0 && Set.Patterns[Pick].Strike==Want) break;
            }
            VERIFY_AI("selectable",Seed<10000);
            AI.Stream.Initialize(Seed);
            Before=AI.PatternsStarted;
            bWasLocked=false;
            Step=2;
            return;
        }
        case 2:
            if (AI.PatternsStarted==Before) return;
            VERIFY_AI("weighted_pick",AI.Current==Cases[Index] && AI.Stage==S::Windup);
            Step=3;
            return;
        case 3:
            if (AI.bTargetLocked && !bWasLocked)
            {
                FrozenYaw=K->GetActorRotation().Yaw;
                bWasLocked=true;
                if (Index==0) H->AddActorWorldOffset(K->GetActorRightVector()*38);
            }
            if (AI.bTargetLocked && FMath::Abs(FMath::FindDeltaAngleDegrees(FrozenYaw,float(K->GetActorRotation().Yaw)))>.5f)
                return Finish(Mode,TEXT("late_tracking"));
            if (AI.Stage==S::Airborne && K->GetCharacterMovement()->IsFalling()) bSawFlight=true;
            if (AI.Stage!=S::Recovery) return;
            // A final rush sweep can enter recovery after this frame's damage batch.
            // Wait only for this strike, then still require exactly one application.
            if (Mode.Strikes.ContainsByPredicate([K](const auto& Hit)
                {return Hit.Source.Get()==K && Hit.AttackId==K->Blade->AttackId;})) return;
            VERIFY_AI("committed",bWasLocked && !K->Blade->bInterrupted && K->Blade->Strike==Cases[Index]);
            VERIFY_AI("single_damage",K->Blade->DamageEvents==1);
            if (AI.Current==E::Shoulder) { VERIFY_AI("shoulder_contact",K->Blade->Contacts==1); }
            else { VERIFY_AI("blade_samples",K->Blade->Samples>0); }
            if (AI.Current==E::LeapSlam) { VERIFY_AI("air_to_ground",bSawFlight && K->GetCharacterMovement()->IsMovingOnGround()); }
            RTPSRuntimeTest::Emit(TEXT("pattern_exercised"),{
                {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("pattern"),UEnum::GetValueAsString(AI.Current)},
                {TEXT("samples"),LexToString(K->Blade->Samples)},{TEXT("contacts"),LexToString(K->Blade->Contacts)},
                {TEXT("damage_events"),LexToString(K->Blade->DamageEvents)},{TEXT("phase"),LexToString(State->BossPhase)}});
            ++Index;
            if (Index==6) { VERIFY_AI("take_49",Damage(49)); Step=4; }
            else if (Index==9) Step=9;
            else Step=1;
            return;
        case 4:
            Snapshot(TEXT("physical_51"));
            VERIFY_AI("physical_51",HP()==51 && State->BossPhase==1 && !State->PhaseChanges);
            Place(135);
            Step=5;
            return;
        case 5:
            if (AI.Stage!=S::Windup) return;
            // Keep the first ground spark separate from the fixed pattern fixture.
            // Otherwise every Place() teleports the knight back into its own fire.
            {
                FHitResult Floor;
                const FVector P(50,-6750,0);
                VERIFY_AI("bare_ground",Mode.GetWorld()->LineTraceSingleByObjectType(Floor,P+FVector(0,0,4000),
                    P-FVector(0,0,2000),FCollisionObjectQueryParams(ECC_WorldStatic)));
                const auto Saved=Origin;
                Origin.SetLocation(Floor.ImpactPoint+FVector(0,0,K->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2));
                Place(135);
                Origin=Saved;
            }
            VERIFY_AI("take_1",Damage(1));
            Step=6;
            return;
        case 6:
            Snapshot(TEXT("first_50"));
            VERIFY_AI("phase_once",HP()==50 && State->BossPhase==2 && State->PhaseChanges==1 &&
                !AI.bPending && !State->bTransitioning && !K->Blade->bAttacking && AI.GustCount==1);
            {
                auto* PC=Cast<ARTPSBossPlayerController>(H->GetController());
                VERIFY_AI("phase_hud",PC && PC->MeadowHUD &&
                    PC->MeadowHUD->ReadElement(TEXT("Objective")).Text.Contains(TEXT("화염 대검")));
            }
            Place(135);
            VERIFY_AI("restore",K->Combat->Restore(10,0));
            Step=7;
            return;
        case 7:
            Snapshot(TEXT("healed_60"));
            VERIFY_AI("healed",HP()==60 && State->BossPhase==2 && Damage(11));
            Step=8;
            return;
        case 8:
            Snapshot(TEXT("recross_49"));
            VERIFY_AI("recross",HP()==49 && State->PhaseChanges==1 && State->BossPhase==2);
            Step=1;
            return;
        case 9:
            H->Combat->Restore(100,0);
            // B11 can also have dealt ground damage on the drag path. Cross
            // the exact 20% boundary from the observed health with a GAS hit.
            VERIFY_AI("critical_damage",HP()>20 && Damage(HP()-20));
            Before=AI.GustCount;
            Step=10;
            return;
        case 10:
            Snapshot(TEXT("critical_20"));
            VERIFY_AI("critical",HP()==20 && AI.bCritical && State->BossPhase==2 && State->PhaseChanges==1);
            WaitUntil=Now+Data.CriticalGustSeconds+.5;
            Step=11;
            return;
        case 11:
            H->Combat->Restore(100,0);
            if (Now<WaitUntil) return;
            VERIFY_AI("critical_gust",AI.GustCount>Before);
            Step=12;
            return;
        case 12:
            H->Combat->Restore(100,0);
            if (!K->Blade->bAttacking) return;
            Resolved=H->Combat->ResolvedStrikes;
            Mode.QueueStrike(K,H,K->Blade->AttackId);
            VERIFY_AI("queued_before_death",Mode.Strikes.Num()>0 && Damage(100));
            WaitUntil=Now+1.4;
            Step=13;
            return;
        case 13:
            if (Now<WaitUntil) return;
            Snapshot(TEXT("death_cancel"));
            VERIFY_AI("no_late_hit",State->Result==ERTPSDuelResult::Victory && !K->Blade->bAttacking &&
                !AI.bPending && !AI.bFollowUp && AI.Stage==S::Stopped && Mode.Strikes.IsEmpty() &&
                H->Combat->ResolvedStrikes==Resolved && State->Decisions==1);
            VERIFY_AI("critical_chain",AI.ChainCount>0);
            Finish(Mode,nullptr);
            return;
        case 20:
            Snapshot(TEXT("before_burst_65"));
            VERIFY_AI("before_burst",HP()==65 && State->BossPhase==1 && !State->PhaseChanges);
            VERIFY_AI("burst",Damage(35));
            Step=21;
            return;
        case 21:
            Snapshot(TEXT("burst_30"));
            VERIFY_AI("overshoot",HP()==30 && State->BossPhase==2 && State->PhaseChanges==1 && !State->bTransitioning);
            Step=22;
            return;
        case 22:
            if (AI.Stage!=S::Windup) return;
            VERIFY_AI("pursuit",K->GetDistanceTo(H)<800 && K->GetDistanceTo(H)>300);
            VERIFY_AI("player_killed",H->Combat->ApplyHit(K,ERTPSDamageKind::Weapon,1000,0));
            Step=24;
            return;
        case 24:
            VERIFY_AI("defeat",AI.Stage==S::Stopped && !AI.bPending && State->Result==ERTPSDuelResult::Defeat);
            Finish(Mode,nullptr);
            return;
        case 23:
            Snapshot(TEXT("lethal_skip"));
            VERIFY_AI("skip_phase",State->BossPhase==1 && !State->PhaseChanges && State->Result==ERTPSDuelResult::Victory);
            Finish(Mode,nullptr);
            return;
        }
#undef VERIFY_AI
    }
};

void StartKnightPatternProbe(ARTPSBossGameMode& Mode)
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !FParse::Param(FCommandLine::Get(),TEXT("RTPSPatternTest"))) return;
    // This test process makes two real map retries. No actor or timer survives the reload.
    static int32 Attempt=0;
    auto Probe=MakeShared<FRTPSPatternProbe>();
    Probe->Attempt=++Attempt;
    Probe->Deadline=Mode.GetWorld()->GetTimeSeconds()+85;
    Mode.GetWorldTimerManager().SetTimer(Probe->Timer,FTimerDelegate::CreateWeakLambda(&Mode,[Probe,&Mode]()
    {
        const auto Active=Probe;
        Active->Tick(Mode);
    }),.025f,true,.4f);
}
#endif
