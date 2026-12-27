#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

// Core ticker keeps observing the camera while the world is paused.
struct FMeadowRewardProbe
{
    FString Case;
    int32 Step=0, Frames=0, Wait=0;
    bool Skipped=false;
    TArray<FString> Checks;
    bool Finish(ARTPSBossPlayerController& PC,const TCHAR* Error=nullptr)
    {
        const auto& Inv=*PC.Inventory;
        const auto& State=*PC.GetWorld()->GetGameState<ARTPSBossGameState>();
        const auto* R=PC.ActiveResult();
        if (!R) R=&State.Summary;
        RTPSRuntimeTest::Emit(TEXT("reward_result"),{
            {TEXT("attempt_id"),State.AttemptId.ToString()},{TEXT("receipt"),R->Attempt.ToString()},
            {TEXT("case"),Case},{TEXT("map"),PC.GetWorld()->GetMapName()},
            {TEXT("result"),Error ? TEXT("FAIL") : TEXT("PASS")},{TEXT("failedStep"),Error ? Error : TEXT("")},
            {TEXT("checks"),FString::Join(Checks,TEXT(","))},{TEXT("step"),LexToString(Step)},
            {TEXT("seconds"),LexToString(R->Seconds)},{TEXT("damage"),LexToString(R->Damage)},
            {TEXT("dodges"),LexToString(R->Dodges)},{TEXT("sets"),LexToString(Inv.Save->Victories.Num())},
            {TEXT("contents"),FString::JoinBy(R->Loot,TEXT(","),[](const FMeadowStack& S)
                {return S.Id.ToString()+TEXT("x")+LexToString(S.Quantity);})},
            {TEXT("claimed"),LexToString(R->bClaimed)},{TEXT("potions"),LexToString(Inv.Potions())},
            {TEXT("seals"),LexToString(Inv.Bag().Count(FMeadowItem::Seal.Id))}});
        if (Error || Case!=TEXT("defeat"))
        {
            if (PC.GetWorld()->WorldType==EWorldType::Game) FPlatformMisc::RequestExit(false);
        }
        else Tap(PC,EKeys::R);
        return false;
    }

    static void Tap(ARTPSBossPlayerController& PC,FKey Key)
    {
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
    }

    bool Tick(ARTPSBossPlayerController& PC)
    {
        if (++Frames>1500) return Finish(PC,TEXT("frame_limit"));
        auto& S=*PC.GetWorld()->GetGameState<ARTPSBossGameState>();
        auto& Inv=*PC.Inventory;
        auto* H=CastChecked<ARTPSHero>(PC.GetPawn());
        auto* K=S.AshKnight.Get();
        auto* Mode=PC.GetWorld()->GetAuthGameMode<ARTPSBossGameMode>();
        const bool Lose=Case==TEXT("defeat"), Win=Case==TEXT("pending");
        if (Frames<20 || !PC.MeadowHUD || (!PC.MeadowHUD->IsVisible() && !S.bTransitioning)) return true;
#define CHECK_REWARD(Name,Expr) do { if (!(Expr)) return Finish(PC,TEXT(Name)); Checks.AddUnique(TEXT(Name)); } while(false)
        if (S.bTransitioning)
        {
            if (S.Result==ERTPSDuelResult::Victory)
            {
                CHECK_REWARD("fixed_before_skip",Inv.Receipt(S.AttemptId) && !Inv.Receipt(S.AttemptId)->bClaimed);
                Skipped=true;
            }
            Tap(PC,EKeys::Enter);
            return true;
        }
        if (Wait>0) { --Wait; return true; }
        if (Step==0)
        {
            if (!Inv.CanEdit(PC)) return true;
            if (!Win && !Lose)
            {
                CHECK_REWARD("restored",Inv.Save->Victories.Num()==1 && Inv.LatestResult());
                Tap(PC,EKeys::Home);
                CHECK_REWARD("review",PC.ActiveResult() && PC.ActiveResult()->Attempt!=S.AttemptId);
                Step=10;
                Wait=5;
                return true;
            }
            CHECK_REWARD("fresh",Inv.Potions()==3 && !Inv.LatestResult());
            if (Win)
            {
                auto Bag=Inv.Bag();
                CHECK_REWARD("fill",Bag.Add(FMeadowItem::Potion.Id,114) && Inv.Commit(PC,Bag,Inv.Save->Field));
            }
            Tap(PC,EKeys::LeftControl);
            Step=1;
            return true;
        }
        if (Step==1)
        {
            if (!H->Combat->IsInvulnerable()) return true;
            K->Blade->Strike=ERTPSStrike::Cleave;
            Mode->QueueStrike(K,H,101);
            Step=2;
            return true;
        }
        if (Step==2)
        {
            if (H->bRolling || H->Combat->IsInvulnerable() || S.CombatStart<0) return true;
            CHECK_REWARD("dodge",S.Summary.Dodges==1);
            CHECK_REWARD("damage",H->Combat->ApplyHit(K,ERTPSDamageKind::Weapon,19,0) &&
                H->Combat->ApplyHit(nullptr,ERTPSDamageKind::Fire,5,0));
            Wait=18;
            Step=3;
            return true;
        }
        if (Step==3)
        {
            CHECK_REWARD("lethal",Lose ? H->Combat->ApplyHit(K,ERTPSDamageKind::Weapon,10000,0) :
                K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,10000,0));
            Step=4;
            Wait=8;
            return true;
        }
        if (Step==4)
        {
            if (PC.MeadowHUD->PaintedAttempt!=S.AttemptId) return true;
            CHECK_REWARD("summary",PC.ActiveResult() && S.Summary.Damage>0 && S.Summary.Seconds>0);
            if (Lose)
            {
                Tap(PC,EKeys::Enter);
                CHECK_REWARD("zero",S.Result==ERTPSDuelResult::Defeat && !Inv.LatestResult() && S.Summary.Loot.IsEmpty());
                return Finish(PC);
            }
            CHECK_REWARD("single_set",Skipped && Inv.RecordVictory(S.Summary) && Inv.Save->Victories.Num()==1);
            Tap(PC,EKeys::Enter);
            CHECK_REWARD("no_partial",PC.ClaimState==EMeadowClaim::Full && Inv.Potions()==117 &&
                !Inv.LatestResult()->bClaimed && !PC.bEnding);
            return Finish(PC);
        }
        if (Step==10)
        {
            const FGuid Id=PC.Reviewing;
            if (Case==TEXT("restore"))
            {
                CHECK_REWARD("persisted",Inv.Receipt(Id)->bClaimed && Inv.Claim(PC,Id)==EMeadowClaim::AlreadyReceived);
                Tap(PC,EKeys::Enter);
                CHECK_REWARD("replay",PC.bEnding);
                return Finish(PC);
            }
            CHECK_REWARD("still_pending",!Inv.Receipt(Id)->bClaimed && Inv.Potions()==117);
            Tap(PC,EKeys::Home);
            CHECK_REWARD("free_slot",!PC.ActiveResult() && Inv.Drop(PC,0,10));
            Tap(PC,EKeys::Home);
            CHECK_REWARD("same_receipt",PC.Reviewing==Id);
            // Make only this isolated run's staging file unwritable.
            const FString Path=RTPSRuntimeTest::Directory()/TEXT("MeadowInventory.sav");
            const FString Temp=Path+TEXT(".tmp");
            TArray<uint8> Before,After;
            auto& Files=IFileManager::Get();
            CHECK_REWARD("block_write",FFileHelper::LoadFileToArray(Before,*Path) && !Files.DirectoryExists(*Temp) &&
                Files.MakeDirectory(*Temp,false));
            Tap(PC,EKeys::Enter);
            CHECK_REWARD("failed_write",Files.DeleteDirectory(*Temp,false,false) && PC.ClaimState==EMeadowClaim::SaveFailed &&
                !PC.bEnding && Inv.Potions()==107 && !Inv.Receipt(Id)->bClaimed &&
                FFileHelper::LoadFileToArray(After,*Path) && Before==After);
            for (int32 I=0;I<10;++I) Tap(PC,EKeys::Enter);
            CHECK_REWARD("once",PC.bEnding && Inv.Receipt(Id)->bClaimed && Inv.Potions()==110 &&
                Inv.Bag().Count(FMeadowItem::Seal.Id)==1 && Inv.Claim(PC,Id)==EMeadowClaim::AlreadyReceived);
            Step=11;
            Wait=8;
            return true;
        }
        if (PC.MeadowHUD->PaintedAttempt!=PC.Reviewing || !PC.MeadowHUD->bPaintedEnding) return true;
        CHECK_REWARD("paint_ending",PC.bEnding);
        Tap(PC,EKeys::BackSpace);
        CHECK_REWARD("back",!PC.bEnding && PC.ActiveResult()->bClaimed);
        Tap(PC,EKeys::Enter);
        CHECK_REWARD("ending",PC.bEnding);
        return Finish(PC);
#undef CHECK_REWARD
    }
};

void StartRewardProbe(ARTPSBossPlayerController& PC)
{
    FString Mode;
    if (RTPSRuntimeTest::Directory().IsEmpty() || !FParse::Value(FCommandLine::Get(),TEXT("RTPSRewardTest="),Mode)) return;
    static int32 Attempt=0;
    auto Probe=MakeShared<FMeadowRewardProbe>();
    Probe->Case=Mode==TEXT("play") ? (++Attempt==1 ? TEXT("defeat") : TEXT("pending")) : Mode;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&PC,[Probe,&PC](float)
    {
        return PC.GetWorld() && !PC.GetWorld()->bIsTearingDown && Probe->Tick(PC);
    }));
}
#endif
