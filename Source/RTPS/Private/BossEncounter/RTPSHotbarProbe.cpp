#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "TimerManager.h"

struct FRTPSHotbarProbe
{
    using Act = EMeadowAction;
    using Reject = EMeadowReject;
    using Bar = FMeadowHotbar;
    FTimerHandle Timer;
    FString Mode;
    TArray<FString> Checks;
    int32 Step = 0;
    double Deadline = 0;
    uint64 Frame = 0;
    FString Mapping;

    void Finish(ARTPSBossPlayerController& PC, const TCHAR* Failed)
    {
        RTPSRuntimeTest::Emit(TEXT("layout_result"),{{TEXT("result"),Failed ? TEXT("FAIL") : TEXT("PASS")},
            {TEXT("failedStep"),Failed ? Failed : TEXT("")},{TEXT("mode"),Mode},
            {TEXT("checks"),LexToString(Checks.Num())},{TEXT("steps"),FString::Join(Checks,TEXT(","))},
            {TEXT("map"),PC.GetWorld()->GetMapName()}});
        PC.GetWorldTimerManager().ClearTimer(Timer);
        if (PC.GetWorld()->WorldType==EWorldType::Game)
            UKismetSystemLibrary::QuitGame(&PC,&PC,EQuitPreference::Quit,false);
    }

    static FString Signature(const Bar& B)
    {
        FString S=B.bLocked ? TEXT("locked") : TEXT("unlocked");
        for (int32 I=0; I<Bar::Count; ++I)
            S+=FString::Printf(TEXT("|%s:%d:%d"),*B.Keys[I].Key.ToString(),B.Keys[I].Mods,int32(B.Actions[I]));
        return S;
    }

    void Tick(ARTPSBossPlayerController& PC)
    {
        if (Frame==GFrameCounter) return;
        Frame=GFrameCounter;
        auto* Hero=Cast<ARTPSHero>(PC.GetPawn());
        auto* State=PC.GetWorld()->GetGameState<ARTPSBossGameState>();
        if (!Hero || !PC.MeadowHUD || !State || !State->AshKnight) return Finish(PC,TEXT("actors"));
        auto& UI=*PC.MeadowHUD;
        auto& Logic=PC.Actions;
        auto& B=UI.Draft.Hotbar;
        auto& Saved=UI.Applied.Hotbar;
        const double Now=PC.GetWorld()->GetTimeSeconds();
        if (Now>Deadline) return Finish(PC,TEXT("time_limit"));
        auto Send = [&](FKey Key, bool Down)
        {
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key,Down ? IE_Pressed : IE_Released,Down ? 1.f : 0.f));
        };
        auto Tap = [&](FKey Key){ Send(Key,true); Send(Key,false); };
        auto Point = [&](int32 I){ return UI.SlotBox(I).GetCenter(); };
        auto Pointer = [&](FVector2D P,bool Down, FKey Key=EKeys::LeftMouseButton)
        {
            const auto& Geo=UI.GetCachedGeometry();
            const auto Screen=Geo.LocalToAbsolute(P);
            const FPointerEvent E(0,Screen,Screen,FTouchKeySet::EmptySet,Key,0,FModifierKeysState());
            if (Down) UI.NativeOnMouseButtonDown(Geo,E);
            else UI.NativeOnMouseButtonUp(Geo,E);
        };
        auto Drag = [&](FVector2D From,FVector2D To)
        {
            Pointer(From,true);
            UI.PointerMove(To);
            Pointer(To,false);
        };
        auto Tool = [&](int32 Index){ return UI.ToolBox(Index).GetCenter(); };
        auto Right = [&](int32 I){ Pointer(Point(I),true,EKeys::RightMouseButton); };
        auto Reason = [](Reject R)->FString
        {
            if (R==Reject::Busy) return TEXT("busy");
            if (R==Reject::Stamina) return TEXT("stamina");
            if (R==Reject::Cooldown) return TEXT("cooldown");
            return FString::FromInt(int32(R));
        };
        auto Rejected = [&](Reject Expected)
        {
            const int32 Previous=Logic.Requests;
            const int32 Attacks=State->LastAttackId;
            Tap(EKeys::Three);
            const auto KeyResult=Logic.Last;
            Tap(EKeys::Tab);
            if (!UI.bClickMode) return false;
            Pointer(Point(6),true);
            Pointer(Point(6),false);
            const auto ClickResult=Logic.Last;
            Tap(EKeys::Tab);
            Send(EKeys::LeftControl,true); Tap(EKeys::One); Send(EKeys::LeftControl,false);
            const auto MacroResult=Logic.Last;
            RTPSRuntimeTest::Emit(TEXT("hotbar_refusal"),{{TEXT("mode"),Mode},{TEXT("expected"),Reason(Expected)},
                {TEXT("key"),Reason(KeyResult)},{TEXT("click"),Reason(ClickResult)},{TEXT("macro"),Reason(MacroResult)}});
            return Previous+3==Logic.Requests && KeyResult==Expected && ClickResult==Expected && MacroResult==Expected &&
                State->LastAttackId==Attacks;
        };
#define B08_TEST(Name, Expr) do { if (!(Expr)) return Finish(PC,TEXT(Name)); Checks.Add(TEXT(Name)); } while(false)
        switch (Step)
        {
        case 0:
        {
            B08_TEST("meadow",PC.GetNetMode()==NM_Standalone && PC.GetWorld()->GetMapName().EndsWith(TEXT("L_BossMeadow")));
            B08_TEST("panels",UI.Parts.Num()==16 && UI.SlotAt(Point(23))==23 && UI.SlotAt(Point(0))==0);
            Bar Unit;
            B08_TEST("exact_modifiers",Unit.Find({EKeys::One,0})==0 && Unit.Find({EKeys::One,1})==12 &&
                Unit.Find({EKeys::One,2})==INDEX_NONE);
            B08_TEST("bounds",!Unit.Bind(-1,{},false) && !Unit.Bind(24,{},false));
            if (Mode==TEXT("bar-edit"))
            {
                PC.ToggleLayoutEdit();
                B08_TEST("open",UI.bEditing);
                Tap(EKeys::One);
                B08_TEST("focus_block",!Logic.Requests && !State->LastAttackId && UI.ActivateSlot(0)==Reject::Focus);
                Drag(Tool(2),Point(6));
                B08_TEST("register",B.Actions[6]==Act::Spin);
                Drag(Point(0),Point(1));
                B08_TEST("swap_keep_keys",B.Actions[1]==Act::Light && B.Actions[0]==Act::Heavy &&
                    B.Keys[0].Key==EKeys::One && B.Keys[1].Key==EKeys::Two);
                Drag(Point(1),Point(0));
                const auto Initial=Signature(B);
                Drag(Point(6),{1,1});
                B08_TEST("drag_cancel",Signature(B)==Initial);
                Drag(Point(6),Tool(10));
                B08_TEST("remove",B.Actions[6]==Act::Empty);
                Drag(Tool(2),Point(6));
                Pointer(Tool(7),true);
                Drag(Point(0),Point(1)); Right(1);
                B08_TEST("locked",B.bLocked && UI.Binding<0 && B.Actions[0]==Act::Light);
                Pointer(Tool(7),true);
                Right(7); UI.BarKey({EKeys::Q,0});
                B08_TEST("direct_conflict",UI.Binding==7 && !UI.BarHint.IsEmpty() && B.Keys[7].Key==EKeys::Eight);
                UI.BarKey({EKeys::J,6});
                B08_TEST("custom_chord",B.Find({EKeys::J,6})==7);
                Drag(Tool(5),Point(7));
                B08_TEST("system_slot",B.Actions[7]==Act::Lock);
                Right(8); UI.BarKey({EKeys::Zero,0});
                B08_TEST("warn",UI.Exchange==9);
                UI.BarKey({EKeys::Escape,0});
                B08_TEST("key_cancel",B.Keys[8].Key==EKeys::Nine && UI.Binding<0);
                Right(8); UI.BarKey({EKeys::Zero,0}); UI.BarKey({EKeys::Enter,0});
                B08_TEST("exchange",B.Keys[8].Key==EKeys::Zero && B.Keys[9].Key==EKeys::Nine);
                UI.Selected=TEXT("Hotbar2");
                UI.Command(EMeadowCommand::Form);
                B08_TEST("vertical",Point(23).Y>Point(12).Y+500 && UI.SlotAt(Point(23))==23);
                UI.Draft.At(TEXT("Hotbar2")).Scale=2;
                UI.UpdateLayout();
                B08_TEST("vertical_fit",UI.Safe.IsInside(Point(12)) && UI.Safe.IsInside(Point(23)));
                UI.Draft.At(TEXT("Hotbar2")).Scale=1;
                UI.Command(EMeadowCommand::Form);
                B08_TEST("grid",Point(16).Y>Point(12).Y && Point(15).X>Point(12).X);
                UI.Command(EMeadowCommand::Preset2);
                B08_TEST("preset_independence",UI.Draft.At(TEXT("Hotbar2")).Form==0 && B.Actions[6]==Act::Spin);
                UI.Command(EMeadowCommand::Preset1);
                UI.EndLayoutEdit(true);
            }
            B08_TEST("profile",!UI.bEditing && !UI.bRecovered && Saved.Actions[6]==Act::Spin && Saved.Find({EKeys::J,6})==7 &&
                Saved.Keys[8].Key==EKeys::Zero && UI.Applied.At(TEXT("Hotbar2")).Form==2);
            Mapping=Signature(Saved);
            PC.ToggleLayoutEdit();
            Pointer(Tool(8),true);
            B08_TEST("reset",Signature(B)==Signature(Unit));
            UI.EndLayoutEdit(false);
            B08_TEST("cancel",Mapping==Signature(Saved));
            PC.RebuildMeadowHUD();
            ++Step;
            return;
        }
        case 1:
        {
            B08_TEST("reload",Mapping==Signature(Saved) && UI.Applied.At(TEXT("Hotbar2")).Form==2);
            Tap(EKeys::Tab);
            Tap(EKeys::One);
            B08_TEST("cursor_focus",UI.bClickMode && !Logic.Requests);
            Pointer(Point(4),true);
            B08_TEST("unequip",!Hero->Blade->IsEquipped() && !Hero->Blade->IsVisible() && UI.ReadElement(TEXT("Equipment")).Text==TEXT("맨손"));
            Pointer(Point(0),true);
            B08_TEST("weapon_gate",Logic.Last==Reject::Weapon && !State->LastAttackId);
            Pointer(Point(4),true);
            Tap(EKeys::Tab);
            B08_TEST("reequip",Hero->Blade->IsEquipped() && Hero->Blade->IsVisible() && !UI.bClickMode);
            B08_TEST("damage",Hero->Combat->ApplyHit(State->AshKnight,ERTPSDamageKind::Weapon,20,0));
            const float Before=Hero->Attributes->GetHealth();
            // Both B08 processes now share the same B12 save, including consumed items.
            const int32 InitialStock=Mode==TEXT("bar-edit") ? 3 : 2;
            B08_TEST("potion_stock",PC.Inventory->Potions()==InitialStock);
            Tap(EKeys::Four);
            B08_TEST("potion",PC.Inventory->Potions()==InitialStock-1 && Hero->Attributes->GetHealth()>Before &&
                UI.ReadElement(TEXT("Item")).Value==InitialStock-1 && Logic.Remaining(Act::Potion,Now)>0);
            const int32 Count=Logic.Requests;
            Send(EKeys::LeftShift,true); Tap(EKeys::One); Send(EKeys::LeftShift,false);
            B08_TEST("no_fallback",Count==Logic.Requests);
            Send(EKeys::LeftShift,true); Send(EKeys::LeftAlt,true); Tap(EKeys::J);
            Send(EKeys::LeftAlt,false); Send(EKeys::LeftShift,false);
            B08_TEST("shift_alt",Logic.Requests==Count+1 && Logic.Last==Reject::None && PC.LockTarget.IsValid());
            Tap(EKeys::Six);
            Tap(EKeys::One);
            B08_TEST("one_only",Logic.Requests==Count+3 && State->LastAttackId==1 && Hero->Blade->Strike==ERTPSStrike::Light);
            B08_TEST("recovery",Rejected(Reject::Busy) && !PC.LockTarget.IsValid());
            ++Step;
            return;
        }
        case 2:
        {
            if (Hero->Blade->bAttacking) return;
            B08_TEST("no_ctrl_roll",!Hero->bRolling);
            const int32 Count=Logic.Requests;
            Send(EKeys::LeftControl,true); Tap(EKeys::One); Send(EKeys::LeftControl,false);
            B08_TEST("ctrl_one_only",Logic.Requests==Count+1 && State->LastAttackId==2 && Hero->Blade->Strike==ERTPSStrike::Spin &&
                PC.LockTarget.IsValid() && !Hero->bRolling);
            B08_TEST("shared_cooldown",Logic.Remaining(Saved.Actions[6],Now)>0 &&
                Logic.Remaining(Saved.Actions[6],Now)==Logic.Remaining(Saved.Actions[2],Now) && Rejected(Reject::Cooldown));
            ++Step;
            return;
        }
        case 3:
        {
            if (Logic.Remaining(Act::Spin,Now)>0 || Hero->Blade->bAttacking) return;
            Tap(EKeys::Six);
            B08_TEST("unlock",!PC.LockTarget.IsValid());
            B08_TEST("spend",Hero->Combat->SpendStamina(Hero->Attributes->GetStamina()));
            B08_TEST("resource",Rejected(Reject::Stamina) && !PC.LockTarget.IsValid());
            ++Step;
            return;
        }
        case 4:
        {
            if (Hero->Attributes->GetStamina()<40) return;
            PC.ToggleLayoutEdit();
            B08_TEST("empty_edit",UI.bEditing);
            Original=Saved;
            Pointer(Tool(9),true);
            UI.EndLayoutEdit(true);
            for (const auto A : Saved.Actions) if (A!=Act::Empty) return Finish(PC,TEXT("clear"));
            // Test a real direct attack with no slotted actions. Restore the test profile afterwards.
            Send(EKeys::LeftMouseButton,true);
            ++Step;
            return;
        }
        case 5:
        {
            Send(EKeys::LeftMouseButton,false);
            B08_TEST("direct_without_slots",State->LastAttackId==3 && Hero->Blade->Strike==ERTPSStrike::Light);
            ++Step;
            return;
        }
        case 6:
        {
            if (Hero->Blade->bAttacking) return;
            Tap(EKeys::LeftControl);
            ++Step;
            return;
        }
        default:
        {
            B08_TEST("ctrl_tap_roll",Hero->bRolling);
            UI.Applied.Hotbar=Original;
            B08_TEST("restore_test_profile",UI.Applied.Save() && Mapping==Signature(UI.Applied.Hotbar));
            const auto Pixels=UWidgetLayoutLibrary::GetViewportSize(&PC);
            RTPSRuntimeTest::Emit(TEXT("layout_sample"),{{TEXT("mode"),Mode},
                {TEXT("width"),LexToString(Pixels.X)},{TEXT("height"),LexToString(Pixels.Y)},
                {TEXT("mapping"),Mapping},{TEXT("slots"),LexToString(Bar::Count)},
                {TEXT("attacks"),LexToString(State->LastAttackId)},{TEXT("potions"),LexToString(PC.Inventory->Potions())}});
            Finish(PC,nullptr);
        }
        }
#undef B08_TEST
    }
    Bar Original;
};

void StartMeadowHotbarProbe(ARTPSBossPlayerController& PC)
{
    auto Probe=MakeShared<FRTPSHotbarProbe>();
    if (!FParse::Value(FCommandLine::Get(),TEXT("RTPSHUDTest="),Probe->Mode) ||
        (Probe->Mode!=TEXT("bar-edit") && Probe->Mode!=TEXT("bar-restore"))) return;
    Probe->Deadline=PC.GetWorld()->GetTimeSeconds()+45;
    PC.GetWorldTimerManager().SetTimer(Probe->Timer,FTimerDelegate::CreateWeakLambda(&PC,[Probe,&PC]()
    {
        const auto Active=Probe;
        Active->Tick(PC);
    }),.2f,true,.85f);
}
#endif
