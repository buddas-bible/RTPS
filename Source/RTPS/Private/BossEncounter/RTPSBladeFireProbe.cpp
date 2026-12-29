#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBladeEmbers.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "TimerManager.h"

struct FRTPSBladeFireProbe
{
    using E=ERTPSStrike;
    using S=ERTPSPatternState;
    int Attempt=0, Step=0, Before=0, PreviousAttack=0, CancelSample=0, CancelHeat=0;
    double Deadline=0, Resume=0;
    uint64 Frame=0;
    FTimerHandle Timer;
    FVector Origin, CheckPoint;
    float Peak=0;
    bool bTell=false;
    TArray<FString> Checks;

    void Finish(ARTPSBossGameMode& Mode,const TCHAR* Failure)
    {
        auto* State=Mode.GetGameState<ARTPSBossGameState>();
        RTPSRuntimeTest::Emit(TEXT("blade_result"),{
            {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("case"),LexToString(Attempt)},
            {TEXT("result"),Failure?TEXT("FAIL"):TEXT("PASS")},{TEXT("failedStep"),Failure?Failure:TEXT("")},
            {TEXT("step"),LexToString(Step)},{TEXT("checks"),FString::Join(Checks,TEXT(","))}});
        Mode.GetWorldTimerManager().ClearTimer(Timer);
        if (!Failure && Attempt==1) Mode.Retry();
    }

    void Tick(ARTPSBossGameMode& Mode)
    {
        if (Frame==GFrameCounter) return;
        Frame=GFrameCounter;
        auto* State=Mode.GetGameState<ARTPSBossGameState>();
        auto* K=State->AshKnight.Get();
        auto& AI=*K->Patterns;
        auto* H=AI.Hero.Get();
        auto& B=*K->Blade;
        auto* World=Mode.GetWorld();
        auto* Grid=World->GetSubsystem<URTPSVegetationGridSubsystem>();
        const double Now=World->GetTimeSeconds();
        const bool Hot=Attempt==2;
        if (Now>Deadline) return Finish(Mode,TEXT("step_timeout"));
        auto Read=[&](UTextureRenderTarget2D* Field,FVector P)
        {
            return UKismetRenderingLibrary::ReadRenderTargetRawUV(World,Field,P.X/16384+.5,P.Y/16384+.5,false);
        };
        auto Bend=[&](FVector P){ return Read(H->GrassBend->Field,P).B; };
        // Place the actors and select a seed, but do not bypass the attack scheduler.
        auto Schedule=[&](E Wanted,int Range,FVector Start)
        {
            K->GetCharacterMovement()->StopMovementImmediately();
            K->SetActorLocationAndRotation(Start,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
            H->GetCharacterMovement()->StopMovementImmediately();
            H->SetActorLocationAndRotation(Start+FVector(Range,0,-67),FRotator(0,180,0),false,nullptr,ETeleportType::TeleportPhysics);
            H->Combat->Restore(100,0);
            const auto& Set=*AI.Definition->PatternSet;
            for (int Seed=1; Seed<10000; ++Seed)
            {
                FRandomStream RNG(Seed);
                const int Pick=Set.Choose(RNG,State->BossPhase,Range,0,AI.Previous);
                if (Pick>=0 && Set.Patterns[Pick].Strike==Wanted)
                {
                    AI.Stream.Initialize(Seed);
                    Before=AI.PatternsStarted;
                    PreviousAttack=B.AttackId;
                    AI.ReadyAt=Now+.18;
                    bTell=false;
                    Peak=0;
                    return true;
                }
            }
            return false;
        };
        auto Report=[&](URTPSBladeComponent& Blade)
        {
            auto* Mask=FindObject<UTextureRenderTarget2D>(nullptr,TEXT("/Game/Materials/RT_GrassCut.RT_GrassCut"));
            const float Pixel=Mask?Read(Mask,Blade.FirstRoot).R:0;
            int Lit=0;
            for (FIntPoint Key:Blade.HeatCells)
                Lit+=Grid->GetCellAtLocation(FVector(FRTPSGrassGrid::CellToWorldCenter(Key),100)).bBurning;
            const auto Cell=Grid->GetCellAtLocation(Blade.FirstRoot);
            RTPSRuntimeTest::Emit(TEXT("blade_check"),{
                {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("attack_id"),LexToString(Blade.AttackId)},
                {TEXT("strike"),UEnum::GetValueAsString(Blade.Strike)},{TEXT("phase"),LexToString(State->BossPhase)},
                {TEXT("samples"),LexToString(Blade.Samples)},{TEXT("flame_activations"),LexToString(Blade.Activations)},
                {TEXT("pressure"),LexToString(Blade.PressureCount)},{TEXT("bend_peak"),LexToString(Peak)},
                {TEXT("roots"),LexToString(Blade.GrassRoots)},{TEXT("pieces"),LexToString(Blade.GrassPieces)},
                {TEXT("root"),Blade.FirstRoot.ToString()},{TEXT("cut_pixel"),LexToString(Pixel)},
                {TEXT("heat_cells"),LexToString(Blade.HeatCells.Num())},{TEXT("ignitions"),LexToString(Blade.Ignitions)},
                {TEXT("burning_cells"),LexToString(Lit)},{TEXT("burning_pieces"),LexToString(Blade.BurningPieces)},
                {TEXT("stumps_burning"),LexToString(Cell.bStumpsBurning)},{TEXT("scrapes"),LexToString(Blade.Scrapes)}});
            return Pixel>0 && Blade.GrassRoots>0 && Blade.GrassPieces==Blade.GrassRoots &&
                Blade.PressureCount>0 && Peak>0 && (Blade.IsFlaming() ?
                (Blade.Ignitions>0 && Lit>=Blade.Ignitions && Blade.BurningPieces>0 && Cell.bStumpsBurning) :
                (Blade.HeatCells.IsEmpty() && !Blade.BurningPieces && !Cell.bBurning));
        };
        auto Observe=[&](URTPSBladeComponent& Blade)
        {
            if (Blade.Tell) bTell=true;
            if (Blade.AttackId!=PreviousAttack && Blade.PressureCount && Peak<=0)
            {
                CheckPoint=Blade.PressurePoint;
                Peak=Bend(CheckPoint);
            }
        };
#define CHECK_BLADE(Name,Expr) do { if (!(Expr)) return Finish(Mode,TEXT(Name)); Checks.Add(TEXT(Name)); } while(false)
        const E Slash=Hot?E::FlameCleave:E::Cleave;
        switch (Step)
        {
        case 0:
            CHECK_BLADE("standalone",World->GetMapName().EndsWith(TEXT("L_BossMeadow")) && Mode.GetNetMode()==NM_Standalone);
            CHECK_BLADE("cold_spawn",!B.IsFlaming() && !B.Activations && !B.Embers && State->BossPhase==1);
            Deadline+=H->GrassBend->RecoverySeconds*(Hot?1:2);
            Origin=K->GetActorLocation();
            if (Hot)
            {
                CHECK_BLADE("half_health",K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,50,0));
                Step=3;
            }
            else
            {
                CHECK_BLADE("hero_attack",H->Blade->StartSwing(E::Light));
                Step=1;
            }
            return;
        case 1:
            Observe(*H->Blade);
            if (H->Blade->bAttacking) return;
            CHECK_BLADE("hero_full_window",H->Blade->Samples==36);
            CHECK_BLADE("hero_cut_bend",Report(*H->Blade));
            Resume=Now+H->GrassBend->RecoverySeconds+.2;
            Step=2;
            return;
        case 2:
            if (Now<Resume) return;
            CHECK_BLADE("hero_recovery",Recovered(*H,Now));
            // Repeat on a fresh strip. Withhold blade ticks until the real montage
            // blends out, simulating a frame spanning the complete contact window.
            H->SetActorLocation(H->GetActorLocation()+FVector(0,600,0),false,nullptr,ETeleportType::TeleportPhysics);
            Resume=Now+.25;
            Step=13;
            return;
        case 13:
            if (Now<Resume) return;
            CHECK_BLADE("late_start",H->Blade->StartSwing(E::Light));
            H->Blade->SetComponentTickEnabled(false);
            Resume=Now+3;
            Step=14;
            return;
        case 14:
            if (H->Blade->bAttacking && Now<Resume) return;
            RTPSRuntimeTest::Emit(TEXT("blade_late_frame"),{
                {TEXT("samples"),LexToString(H->Blade->Samples)},{TEXT("roots"),LexToString(H->Blade->GrassRoots)},
                {TEXT("pieces"),LexToString(H->Blade->GrassPieces)},{TEXT("interrupted"),LexToString(H->Blade->bInterrupted)}});
            CHECK_BLADE("late_sweep",!H->Blade->bAttacking && !H->Blade->bInterrupted && H->Blade->Samples==36 &&
                H->Blade->GrassRoots>0 && H->Blade->GrassPieces==H->Blade->GrassRoots);
            Step=4;
            return;
        case 3:
            if (State->BossPhase!=2) return;
            CHECK_BLADE("blade_and_armor",B.IsFlaming() && B.Activations==1 && B.Embers && B.Embers->GetProcMeshSection(0)
                && B.Embers->GetMaterial(0) && K->GetMesh()->GetOverlayMaterial() && B.DrawSound);
            Step=4;
            return;
        case 4:
            CHECK_BLADE("schedule_slash",Schedule(Slash,135,Origin));
            Step=5;
            return;
        case 5:
            if (AI.PatternsStarted==Before) return;
            Observe(B);
            if (AI.Stage!=S::Recovery) return;
            CHECK_BLADE("telegraph",bTell && !B.Tell && B.Strike==Slash && !B.bInterrupted);
            CHECK_BLADE("slash_cut_and_heat",Report(B));
            Resume=Now+H->GrassBend->RecoverySeconds+.15;
            // Keep later attacks and periodic gusts out of the sampled patch.
            AI.ReadyAt=Resume+1;
            AI.NextGust=Resume+10;
            Step=6;
            return;
        case 6:
            // Fire damage can trigger the critical HP transition during a long
            // recovery and bring NextGust forward again. Isolate this strike
            // until the original pressure sample has been read back.
            if (Hot && AI.NextGust < Resume) AI.NextGust=Resume+10;
            if (Now<Resume) return;
            CHECK_BLADE("slash_recovery",Recovered(*H,Now));
            if (!Hot)
            {
                CHECK_BLADE("end_first",K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,200,0));
                Step=7;
            }
            else
            {
                CHECK_BLADE("schedule_drag",Schedule(E::DragRush,480,Origin+FVector(0,500,0)));
                Step=8;
            }
            return;
        case 7:
            if (State->Result==ERTPSDuelResult::Victory) Finish(Mode,nullptr);
            return;
        case 8:
            if (AI.PatternsStarted==Before) return;
            Observe(B);
            if (AI.Stage!=S::Recovery) return;
            CHECK_BLADE("drag_played",B.Strike==E::DragRush && !B.bInterrupted && B.Activations==1);
            CHECK_BLADE("drag_cut_and_heat",Report(B) && B.Scrapes>0);
            // The last movement sweep may have queued a hit for the post-update tick.
            AI.ReadyAt=Now+2;
            Step=12;
            return;
        case 12:
            CHECK_BLADE("drag_damage",B.DamageEvents==1);
            // At 600 cm LeapSlam excludes the previous DragRush. Only DragRush
            // reaches 680 cm, so the ordinary fallback allows a repeat here.
            CHECK_BLADE("next_drag",Schedule(E::DragRush,680,Origin+FVector(0,-500,0)));
            Step=9;
            return;
        case 9:
            if (AI.PatternsStarted==Before || AI.Stage!=S::Rush || B.Samples<4) return;
            CHECK_BLADE("interrupt_live",B.bAttacking && B.Strike==E::DragRush);
            B.Interrupt();
            CancelSample=B.Samples;
            CancelHeat=B.HeatCells.Num();
            AI.ReadyAt=Now+3;
            Resume=Now+.34;
            Step=10;
            return;
        case 10:
            if (Now<Resume) return;
            CHECK_BLADE("cancel_stops_trace",B.bInterrupted && !B.bAttacking && B.Samples==CancelSample &&
                B.HeatCells.Num()==CancelHeat && B.Activations==1);
            CHECK_BLADE("finish",K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,200,0));
            Step=11;
            return;
        case 11:
            if (State->Result!=ERTPSDuelResult::Victory) return;
            CHECK_BLADE("fx_stopped",!B.IsFlaming() && !B.Embers && !K->GetMesh()->GetOverlayMaterial());
            Finish(Mode,nullptr);
            return;
        }
#undef CHECK_BLADE
    }

    bool Recovered(ARTPSHero& Hero,double Now) const
    {
        const float Weight=UKismetRenderingLibrary::ReadRenderTargetRawUV(Hero.GetWorld(),Hero.GrassBend->Field,
            CheckPoint.X/16384+.5,CheckPoint.Y/16384+.5,false).B;
        RTPSRuntimeTest::Emit(TEXT("blade_recovery"),{
            {TEXT("case"),LexToString(Attempt)},{TEXT("step"),LexToString(Step)},
            {TEXT("seconds"),LexToString(Now)},{TEXT("duration"),LexToString(Hero.GrassBend->RecoverySeconds)},
            {TEXT("point"),CheckPoint.ToString()},{TEXT("peak"),LexToString(Peak)},{TEXT("rest"),LexToString(Weight)}});
        return Peak>0 && Weight==0;
    }
};

void StartBladeFireProbe(ARTPSBossGameMode& Mode)
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !FParse::Param(FCommandLine::Get(),TEXT("RTPSBladeFireTest"))) return;
    static int Attempt=0;
    auto Probe=MakeShared<FRTPSBladeFireProbe>();
    Probe->Attempt=++Attempt;
    Probe->Deadline=Mode.GetWorld()->GetTimeSeconds()+70;
    Mode.GetWorldTimerManager().SetTimer(Probe->Timer,FTimerDelegate::CreateWeakLambda(&Mode,[Probe,&Mode]()
    {
        const auto Active=Probe;
        Active->Tick(Mode);
    }),.025f,true,.6f);
}
#endif
