#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "Components/DirectionalLightComponent.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"

// Run the two attempts in separate worlds, sharing only the game instance's saved profile.
// We control spacing and AI recovery. Only the normal weapon, contact and loot paths change stats.
struct FMeadowDemoRun
{
    enum class EStep { Ready, Edit, Engage, Duel, Result, Ending };
    EStep Step=EStep::Ready;
    int32 Frames=0, Delay=20, Presses=0, Seals=0, Potions=0;
    bool Retry=false, Night=false;
    static void Tap(ARTPSBossPlayerController& PC,FKey Key)
    {
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
    }

    bool Tick(ARTPSBossPlayerController& PC)
    {
        auto* W=PC.GetWorld();
        if (!W || W->bIsTearingDown) return false;
        auto& S=*W->GetGameState<ARTPSBossGameState>();
        auto& D=*W->GetAuthGameMode<ARTPSBossGameMode>()->Director;
        auto& K=*S.AshKnight;
        auto& H=*CastChecked<ARTPSHero>(PC.GetPawn());
        auto& Bag=*PC.Inventory;
        auto& AI=*K.Patterns;
        const auto Id=S.AttemptId.ToString();
        const int32 Count=Bag.Bag().Count(FMeadowItem::Seal.Id);
        auto Report=[&](const TCHAR* Check,bool Ok=true)
        {
            RTPSRuntimeTest::Emit(TEXT("demo_step"),{{TEXT("attempt_id"),Id},
                {TEXT("step"),Check},{TEXT("ok"),LexToString(Ok)},{TEXT("retry"),LexToString(Retry)},
                {TEXT("state"),LexToString(int32(Step))},{TEXT("phase"),LexToString(S.BossPhase)},
                {TEXT("hp"),LexToString(K.Attributes->GetHealth())},{TEXT("hero_hp"),LexToString(H.Attributes->GetHealth())},
                {TEXT("seals"),LexToString(Bag.Bag().Count(FMeadowItem::Seal.Id))},
                {TEXT("potions"),LexToString(Bag.Potions())},{TEXT("presses"),LexToString(Presses)},
                {TEXT("time"),LexToString(W->GetTimeSeconds())}});
            if (!Ok) FPlatformMisc::RequestExit(false);
            return Ok;
        };
        if (++Frames>3600) return Report(TEXT("timeout"),false);
        if (Delay>0) { --Delay; return true; }
        if (!PC.MeadowHUD || !D.bReady || !D.DuelInk || !D.MeadowGrade || !Bag.IsWritable())
            return Report(TEXT("assets_or_profile"),false);
        auto& UI=*PC.MeadowHUD;
        const FName HP(TEXT("HeroHP"));
        if (Step==EStep::Ready)
        {
            if (PC.bDemoTitle && !PC.bTitlePainted) return true;
            Retry=!PC.bDemoTitle;
            if (!Retry)
            {
                if (!PC.bTitlePainted || !PC.IsMoveInputIgnored()) return Report(TEXT("title"),false);
                Report(TEXT("title"));
                Tap(PC,EKeys::Enter);
            }
            if (PC.bDemoTitle || PC.IsMoveInputIgnored() || S.BossPhase!=1 || S.PhaseChanges ||
                K.Blade->IsFlaming() || D.Sun->Intensity<=0 || D.Moon->Intensity>0)
                return Report(TEXT("morning"),false);
            Seals=Count;
            Potions=Bag.Potions();
            if (const auto* Previous=Bag.LatestResult())
            {
                if (!Previous->bClaimed || !UI.Applied.At(HP).bMoved) return Report(TEXT("restore"),false);
                RTPSRuntimeTest::Emit(TEXT("demo_restored"),{{TEXT("receipt"),Previous->Attempt.ToString()},
                    {TEXT("attempt_id"),Id},{TEXT("offset"),UI.Applied.At(HP).Offset.ToString()}});
            }
            if (!Retry)
            {
                PC.ToggleLayoutEdit();
                Step=EStep::Edit;
                Delay=6;
            }
            else
            {
                if (!UI.Applied.At(HP).bMoved) return Report(TEXT("hud_restore"),false);
                Report(TEXT("retry_morning"));
                Step=EStep::Engage;
            }
            return true;
        }
        if (Step==EStep::Edit)
        {
            if (!UI.IsEditingLayout()) return Report(TEXT("hud_open"),false);
            UI.Selected=HP;
            const auto Initial=UI.Parts.FindChecked(HP).Bounds.GetCenter();
            UI.MoveSelected(Initial+FVector2D(48,0),false);
            UI.Command(EMeadowCommand::Apply);
            if (UI.IsEditingLayout() || !UI.Applied.At(HP).bMoved ||
                UI.Parts.FindChecked(HP).Bounds.GetCenter().Equals(Initial,1)) return Report(TEXT("hud_move"),false);
            RTPSRuntimeTest::Emit(TEXT("demo_hud"),{{TEXT("attempt_id"),Id},
                {TEXT("offset"),UI.Applied.At(HP).Offset.ToString()}});
            Report(TEXT("hud_saved"));
            Delay=8;
            Step=EStep::Engage;
            return true;
        }
        if (Step==EStep::Engage)
        {
            if (!S.bInCombat)
            {
                PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W,IE_Pressed,1.f));
                return true;
            }
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W,IE_Released,0.f));
            if (D.Meetings!=1) return Report(TEXT("encounter"),false);
            Report(TEXT("encounter"));
            Step=EStep::Duel;
        }
        if (S.bTransitioning) return true;
        if (Step==EStep::Duel && S.Result==ERTPSDuelResult::Fighting)
        {
            if (S.BossPhase==2 && !Night)
            {
                if (S.PhaseChanges!=1 || !D.bSunset || !K.Blade->IsFlaming() || D.Moon->Intensity<=0 ||
                    D.Sun->Intensity>0 || D.Requests!=1) return Report(TEXT("ignition"),false);
                Night=true;
                Report(TEXT("night"));
            }
            if (Night && !Retry) return true; // leave the player exposed to live phase-two attacks
            AI.ReadyAt=W->GetTimeSeconds()+.6;
            if (!H.Blade->bAttacking)
            {
                H.GetCharacterMovement()->StopMovementImmediately();
                H.SetActorLocationAndRotation(K.GetActorLocation()+FVector(135,0,-67),FRotator(0,180,0),
                    false,nullptr,ETeleportType::TeleportPhysics);
                PC.SetControlRotation(FRotator(-7,180,0));
                Tap(PC,EKeys::One);
                ++Presses;
                Delay=8;
            }
            return true;
        }
        if (Step==EStep::Duel)
        {
            if (!Night || S.Decisions!=1 || (Retry ? S.Result!=ERTPSDuelResult::Victory : S.Result!=ERTPSDuelResult::Defeat))
                return Report(TEXT("outcome"),false);
            Step=EStep::Result;
        }
        if (UI.PaintedAttempt!=S.AttemptId || !PC.ActiveResult()) return true;
        if (!Retry)
        {
            if (Bag.Receipt(S.AttemptId) || Count!=Seals || Bag.Potions()!=Potions || !S.Summary.Loot.IsEmpty())
                return Report(TEXT("loss_loot"),false);
            Report(TEXT("defeat"));
            Tap(PC,EKeys::R);
            return false;
        }
        if (Step==EStep::Result)
        {
            if (D.Victories!=1 || !Bag.Receipt(S.AttemptId) || PC.ActiveResult()->bClaimed)
                return Report(TEXT("victory_receipt"),false);
            Report(TEXT("victory"));
            for (int32 I=0; I<4; ++I) Tap(PC,EKeys::Enter);
            Step=EStep::Ending;
            Delay=12;
            return true;
        }
        if (!UI.bPaintedEnding || !PC.bEnding || !PC.ActiveResult()->bClaimed ||
            Count!=Seals+1 || Bag.Potions()!=Potions+3) return Report(TEXT("claim"),false);
        Report(TEXT("ending"));
        FPlatformMisc::RequestExit(false);
        return false;
    }
};

void StartMeadowDemoTests(ARTPSBossPlayerController& PC)
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || PC.GetWorld()->WorldType!=EWorldType::Game) return;
    if (FParse::Param(FCommandLine::Get(),TEXT("MeadowBench")))
    {
        extern void StartMeadowBenchmark(ARTPSBossPlayerController&);
        StartMeadowBenchmark(PC);
    }
    else if (FParse::Param(FCommandLine::Get(),TEXT("MeadowFlow")))
    {
        auto Run=MakeShared<FMeadowDemoRun>();
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&PC,[Run,&PC](float)
        {
            return Run->Tick(PC);
        }));
    }
}
#endif
