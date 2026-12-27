#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/RTPSRuntimeTest.h"
#include "Misc/CommandLine.h"
#include "TimerManager.h"

struct FRTPSInventoryProbe
{
    using Act=EMeadowAction;
    using Reject=EMeadowReject;
    FTimerHandle Timer;
    TArray<FString> Checks;
    FString Case;
    int32 Step=0;
    double Deadline=0;

    void Finish(ARTPSBossPlayerController& PC,const TCHAR* Failure=nullptr)
    {
        PC.GetWorldTimerManager().ClearTimer(Timer);
        const auto* State=PC.GetWorld()->GetGameState<ARTPSBossGameState>();
        const auto& Inv=*PC.Inventory;
        RTPSRuntimeTest::Emit(TEXT("inventory_result"),{
            {TEXT("attempt_id"),State ? State->AttemptId.ToString() : TEXT("")},
            {TEXT("case"),Case},{TEXT("map"),PC.GetWorld()->GetMapName()},
            {TEXT("result"),Failure ? TEXT("FAIL") : TEXT("PASS")},
            {TEXT("failedStep"),Failure ? Failure : TEXT("")},
            {TEXT("checks"),FString::Join(Checks,TEXT(","))},
            {TEXT("potions"),LexToString(Inv.Potions())},{TEXT("hand"),Inv.Bag().MainHand.ToString()},
            {TEXT("swordsInBag"),LexToString(Inv.Bag().Count(FMeadowItem::Sword.Id))}});
        if (!Failure && Case==TEXT("play")) PC.GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()->Retry();
    }

    void Tick(ARTPSBossPlayerController& PC)
    {
        auto* World=PC.GetWorld();
        auto* State=World->GetGameState<ARTPSBossGameState>();
        auto* H=Cast<ARTPSHero>(PC.GetPawn());
        auto& Inv=*PC.Inventory;
        if (!State || !H || !State->AshKnight || !PC.MeadowHUD) return Finish(PC,TEXT("actors"));
        if (World->GetTimeSeconds()>Deadline) return Finish(PC,TEXT("time_limit"));
        auto& UI=*PC.MeadowHUD;
        auto& Blade=*H->Blade;
        auto& Bar=UI.Applied.Hotbar;
        auto Tap=[&](FKey Key)
        {
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
        };
        auto Pointer=[&](FVector2D P,bool Down)
        {
            const auto& Geo=UI.GetCachedGeometry();
            const auto Screen=Geo.LocalToAbsolute(P);
            const FPointerEvent E(0,Screen,Screen,FTouchKeySet::EmptySet,EKeys::LeftMouseButton,0,FModifierKeysState());
            if (Down) UI.NativeOnMouseButtonDown(Geo,E);
            else UI.NativeOnMouseButtonUp(Geo,E);
        };
        auto Click=[&](int32 I)
        {
            const auto Point=UI.BagBox(I).GetCenter();
            Pointer(Point,true);
            Pointer(Point,false);
        };
        auto Quantity=[&](int32 I){return Inv.Bag().Slots[I].Quantity;};
        auto OneBlade=[&]()
        {
            TInlineComponentArray<URTPSBladeComponent*> Blades(H);
            return Blades.Num()==1 && Blade.IsEquipped() && Blade.GetNumSections()==1 &&
                Blade.GetAttachParent()==H->GetMesh() && Blade.GetAttachSocketName()==TEXT("hand_r") && Blade.IsVisible();
        };
        auto Unarmed=[&]()
        {
            return !Blade.IsEquipped() && !Blade.IsVisible() && !Blade.GetAttachParent() && Blade.GetNumSections()==0 &&
                !Blade.bAttacking && !Blade.IsComponentTickEnabled() && Inv.Bag().MainHand.IsNone() &&
                Inv.Bag().Count(FMeadowItem::Sword.Id)==1 && UI.ReadElement(TEXT("Equipment")).Text==TEXT("맨손");
        };
        auto Linked=[&](){return Bar.Actions[3]==Act::Potion && Bar.Actions[6]==Act::Potion &&
            Bar.Keys[6].Key==EKeys::Seven && Bar.Actions[4]==Act::Sword;};
        auto Field=[&](int32 N,int32 Total)
        {
            for (auto* A:TActorRange<ARTPSMeadowPickup>(World))
            {
                if (A->Stack.Id!=FMeadowItem::Potion.Id) return false;
                --N;
                Total-=A->Stack.Quantity;
            }
            return N==0 && Total==0;
        };
#define B12_CHECK(Name,Expr) do { if (!(Expr)) return Finish(PC,TEXT(Name)); Checks.Add(TEXT(Name)); } while(false)
        if (Step==0)
        {
            State->AshKnight->Patterns->Stop(TEXT("inventory_test"));
            B12_CHECK("standalone_meadow",PC.GetNetMode()==NM_Standalone && World->WorldType==EWorldType::PIE &&
                World->GetMapName().EndsWith(TEXT("L_BossMeadow")) && Inv.IsWritable());
            if (Case!=TEXT("play"))
            {
                B12_CHECK("restore_count",Inv.Potions()==8 && UI.ReadElement(TEXT("Item")).Value==8);
                B12_CHECK("restore_equipment",Unarmed());
                B12_CHECK("restore_bindings",Linked());
                B12_CHECK("restore_field",Field(1,2) && Inv.Nearest(PC));
                return Finish(PC);
            }
            B12_CHECK("initial",Inv.Potions()==3 && OneBlade() && Field(2,10));
            PC.ToggleLayoutEdit();
            B12_CHECK("editing",UI.bEditing);
            Pointer(UI.ToolBox(3).GetCenter(),true);
            UI.PointerMove(UI.SlotBox(6).GetCenter());
            Pointer(UI.SlotBox(6).GetCenter(),false);
            UI.EndLayoutEdit(true);
            B12_CHECK("two_potion_slots",Linked());
            auto* First=Inv.Nearest(PC);
            Tap(EKeys::G);
            B12_CHECK("pickup_8",First && Quantity(0)==8 && Field(1,5));
            B12_CHECK("duplicate_pickup",!Inv.Pickup(PC,First) && Inv.Potions()==8);
            Tap(EKeys::G);
            B12_CHECK("8_plus_5_is_10_3",Quantity(0)==10 && Quantity(1)==3 && Field(0,0));
            B12_CHECK("negative",!Inv.Drop(PC,0,-1) && !Inv.Split(PC,1,-1) && Inv.Potions()==13);
            Tap(EKeys::I);
            B12_CHECK("bag_open",UI.bBagOpen);
            Step=1;
            return;
        }
        if (Step==1)
        {
            Click(1); Click(16);
            B12_CHECK("split",Quantity(1)==2 && Quantity(2)==1);
            Click(2); Click(17); Click(1);
            B12_CHECK("merge",Quantity(1)==3 && Quantity(2)==0);
            Click(0);
            for (int I=1;I<10;++I) Click(14);
            Click(18);
            B12_CHECK("drop_10",Field(1,10) && Inv.Potions()==3);
            Click(1); Click(18);
            B12_CHECK("blocked_drop",Field(1,10) && Inv.Potions()==3 && !UI.BagNotice.IsEmpty());
            Tap(EKeys::I); Tap(EKeys::G);
            B12_CHECK("reacquire",Field(0,0) && Inv.Potions()==13 && Quantity(1)==10 && Quantity(0)==3);
            B12_CHECK("second_drop",Inv.Drop(PC,1,10) && Field(1,10));
            Tap(EKeys::Four);
            B12_CHECK("full_health",Inv.Potions()==3 && PC.Actions.Last==Reject::Full);
            Step=2;
            return;
        }
        if (Step>=2 && Step<=4)
        {
            if (PC.Actions.Remaining(Act::Potion,World->GetTimeSeconds())>0) return;
            B12_CHECK("gas_hit",H->Combat->ApplyHit(State->AshKnight,ERTPSDamageKind::Weapon,20,0));
            const float Before=H->Attributes->GetHealth();
            if (Step==2) { Tap(EKeys::I); Click(0); Click(15); Tap(EKeys::I); }
            else Tap(Step==3 ? EKeys::Seven : EKeys::Four);
            B12_CHECK("heal_and_consume",H->Attributes->GetHealth()>Before && Inv.Potions()==4-Step &&
                UI.ReadElement(TEXT("Item")).Value==4-Step);
            if (Step==2)
            {
                Tap(EKeys::Seven);
                B12_CHECK("shared_cooldown",PC.Actions.Last==Reject::Cooldown && Inv.Potions()==2);
            }
            ++Step;
            return;
        }
        if (Step==5)
        {
            B12_CHECK("both_depleted",UI.ActivateSlot(3)==Reject::Depleted && UI.ActivateSlot(6)==Reject::Depleted);
            Tap(EKeys::G);
            Tap(EKeys::I); Click(0); Click(14); Click(18); Tap(EKeys::I);
            B12_CHECK("drop_two",Inv.Potions()==8 && Field(1,2));
            Tap(EKeys::Five);
            B12_CHECK("hotkey_detach",Unarmed());
            Tap(EKeys::One);
            B12_CHECK("weapon_gate",PC.Actions.Last==Reject::Weapon && !Blade.bAttacking &&
                PC.Actions.Check(PC,Act::Heavy)==Reject::Weapon && PC.Actions.Check(PC,Act::Spin)==Reject::Weapon);
            Tap(EKeys::I); Click(12); Tap(EKeys::I);
            B12_CHECK("equipment_panel_attach",OneBlade());
            Tap(EKeys::One);
            B12_CHECK("attack",Blade.bAttacking && Blade.IsComponentTickEnabled());
            Tap(EKeys::Five);
            B12_CHECK("busy_reject",PC.Actions.Last==Reject::Busy && Blade.bAttacking && OneBlade());
            Step=6;
            return;
        }
        if (Step==6)
        {
            if (Blade.bAttacking || !Inv.CanEdit(PC)) return;
            Tap(EKeys::I); Click(12); Tap(EKeys::I);
            B12_CHECK("panel_detach",Unarmed());
            Tap(EKeys::Five);
            B12_CHECK("one_weapon_one_detector",OneBlade());
            Tap(EKeys::Five);
            B12_CHECK("saved_unarmed",Unarmed() && Linked() && Field(1,2));
            B12_CHECK("finish_duel",State->AshKnight->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,10000,0));
            Step=7;
            return;
        }
        if (State->Result==ERTPSDuelResult::Victory) Finish(PC);
#undef B12_CHECK
    }
};

void StartMeadowInventoryProbe(ARTPSBossPlayerController& PC)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(),TEXT("RTPSInventoryTest="),Mode)) return;
    static int32 Attempt=0;
    auto Probe=MakeShared<FRTPSInventoryProbe>();
    Probe->Case=Mode==TEXT("restore") ? TEXT("restore") : (++Attempt==1 ? TEXT("play") : TEXT("retry"));
    Probe->Deadline=PC.GetWorld()->GetTimeSeconds()+45;
    PC.GetWorldTimerManager().SetTimer(Probe->Timer,FTimerDelegate::CreateWeakLambda(&PC,[Probe,&PC]()
    {
        const auto Active=Probe;
        Active->Tick(PC);
    }),.15f,true,1.f);
}
#endif
