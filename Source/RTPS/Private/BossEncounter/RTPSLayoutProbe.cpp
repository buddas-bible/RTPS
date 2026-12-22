#if UE_BUILD_DEVELOPMENT

#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "Game/RTPSRuntimeTest.h"
#include "InputAction.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"

// Development-only. Route synthetic points through the same hit test and command
// dispatch as real pointer events. Never write to the player's profile.
struct FRTPSLayoutProbe
{
    using E = EMeadowCommand;
    FTimerHandle Timer;
    FString Mode;
    int32 Step = 0;
    uint64 LastFrame = 0;
    FVector2D Placed = FVector2D::ZeroVector;
    FVector2D Ring = FVector2D::ZeroVector;
    int32 Checks = 0;
    TArray<FString> PassedSteps;

    void Passed(const TCHAR* Name)
    {
        ++Checks;
        PassedSteps.AddUnique(Name);
    }

    void Finish(ARTPSBossPlayerController& PC, const TCHAR* Failure)
    {
        RTPSRuntimeTest::Emit(TEXT("layout_result"), {{TEXT("result"),Failure ? TEXT("FAIL") : TEXT("PASS")},
            {TEXT("failedStep"), Failure ? Failure : TEXT("")}, {TEXT("mode"),Mode},
            {TEXT("checks"),LexToString(Checks)}, {TEXT("steps"),FString::Join(PassedSteps,TEXT(","))},
            {TEXT("map"),PC.GetWorld()->GetMapName()}});
        PC.GetWorldTimerManager().ClearTimer(Timer);
        if (PC.GetWorld()->WorldType == EWorldType::Game)
            UKismetSystemLibrary::QuitGame(&PC,&PC,EQuitPreference::Quit,false);
    }

    void Tick(ARTPSBossPlayerController& PC)
    {
        if (GFrameCounter <= LastFrame+2) return;
        LastFrame = GFrameCounter;
        auto* State = PC.GetWorld()->GetGameState<ARTPSBossGameState>();
        auto* Hero = Cast<ARTPSHero>(PC.GetPawn());
        if (!State || !Hero || !PC.MeadowHUD || !State->AshKnight) return Finish(PC,TEXT("actors"));
        auto& UI = *PC.MeadowHUD;
        auto* Boss = State->AshKnight.Get();
        const FName HP(TEXT("HeroHP")), Energy(TEXT("Stamina")), Buff(TEXT("Effects")), Wind(TEXT("Wind")),
            Item(TEXT("Item")), Goal(TEXT("Objective"));
        auto& Parts = UI.Parts;
        auto& Health = Parts.FindChecked(HP);
        auto& Circle = Parts.FindChecked(Energy);
        auto& Effects = Parts.FindChecked(Buff);
        auto Click = [&](E Act)
        {
            const auto* B = UI.Buttons.FindByPredicate([&](const auto& Entry){return Entry.Action==Act;});
            if (!B) return;
            const auto Point = B->Bounds.GetCenter();
            UI.PointerDown(Point);
            UI.PointerUp();
        };
        auto Choose = [&](FName Id)
        {
            for (int32 I=0; I<UI.Order.Num() && UI.Selected!=Id; ++I) Click(E::Next);
            return UI.Selected == Id;
        };
        auto Inject = [&](const TCHAR* Name)
        {
            auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC.GetLocalPlayer());
            auto* Action = LoadObject<UInputAction>(nullptr,Name);
            if (!Input || !Action) return false;
            Input->InjectInputForAction(Action,FInputActionValue(true),{},{});
            return true;
        };
        auto Position = [](UWidget* W){return CastChecked<UCanvasPanelSlot>(W->Slot)->GetPosition();};
        auto Shape = [&]()
        {
            return Health.LastForm==1 && Health.Segments[1]->IsVisible() && Health.Variant->IsVisible() &&
                FMath::IsNearlyEqual(Health.Panel->GetRenderTransform().Scale.X,1.3f,.001f) &&
                FMath::IsNearlyEqual(Health.Panel->GetRenderOpacity(),.7f,.001f) &&
                Circle.LastForm==1 && Circle.Segments.Num()==36 && Circle.Variant->IsVisible() &&
                Parts.FindChecked(Wind).Variant->IsVisible() && Effects.LastForm==2;
        };
        auto Record = [&]()
        {
            auto Pixels = UWidgetLayoutLibrary::GetViewportSize(&PC);
            auto Center = Position(Health.Panel)*UI.UIScale;
            RTPSRuntimeTest::Emit(TEXT("layout_sample"),{
                {TEXT("mode"),Mode},{TEXT("width"),LexToString(Pixels.X)},{TEXT("height"),LexToString(Pixels.Y)},
                {TEXT("dpi"),LexToString(UI.UIScale)},{TEXT("x"),LexToString(Center.X)},{TEXT("y"),LexToString(Center.Y)},
                {TEXT("scale"),LexToString(Health.Panel->GetRenderTransform().Scale.X)},
                {TEXT("opacity"),LexToString(Health.Panel->GetRenderOpacity())},
                {TEXT("hp"),LexToString(Health.LastForm)},{TEXT("stamina"),LexToString(Circle.LastForm)},
                {TEXT("wind"),LexToString(Parts.FindChecked(Wind).LastForm)},{TEXT("effects"),LexToString(Effects.LastForm)},
                {TEXT("preset"),LexToString(UI.Applied.Active+1)}, {TEXT("attacks_while_editing"),LexToString(State->LastAttackId)},
                {TEXT("recovered"),LexToString(UI.bRecovered)}});
        };
#define B07_CHECK(Key, Condition) do { if (!(Condition)) return Finish(PC,TEXT(Key)); Passed(TEXT(Key)); } while(false)
        switch (Step++)
        {
        case 0:
        {
            B07_CHECK("meadow", PC.GetWorld()->GetMapName().EndsWith(TEXT("L_BossMeadow")) && PC.GetNetMode()==NM_Standalone);
            B07_CHECK("elements", Parts.Num()==16 && Parts.Contains(TEXT("Hotbar1")) && Parts.Contains(TEXT("Hotbar2")) && UI.View.X>0);
            if (Mode==TEXT("restore"))
            {
                B07_CHECK("restore", !UI.bRecovered && !UI.Applied.Active && Shape() && UI.Applied.At(HP).bMoved);
                Placed = Position(Health.Panel);
                Record();
            }
            else
            {
                B07_CHECK("corruption", UI.bRecovered == (Mode==TEXT("recover")) && !Health.LastForm && Health.Panel->IsVisible());
                if (Mode==TEXT("recover")) Record();
            }
            PC.ToggleLayoutEdit();
            B07_CHECK("edit", UI.bEditing && State->bLayoutEditing && PC.ShouldShowMouseCursor());
            B07_CHECK("input", Inject(TEXT("/Game/BossEncounter/Input/IA_BossAttack.IA_BossAttack")) &&
                Inject(TEXT("/Game/BossEncounter/Input/IA_BossRoll.IA_BossRoll")));
            return;
        }
        case 1:
        {
            B07_CHECK("combat_block", !State->LastAttackId && !Hero->bRolling && !Hero->Blade->bAttacking);
            if (Mode==TEXT("recover"))
            {
                Click(E::Apply);
                FMeadowProfile Copy;
                B07_CHECK("repaired", !UI.bEditing && Copy.Load() && !Copy.At(HP).Form);
                return Finish(PC,nullptr);
            }
            if (Mode==TEXT("edit"))
            {
                UI.PointerDown(Health.Bounds.GetCenter());
                UI.PointerMove(UI.Safe.GetCenter()+FVector2D(1,1));
                B07_CHECK("alignment", UI.bDragging && UI.Guides.X>=0 && UI.Guides.Y>=0);
                UI.PointerMove(UI.Safe.Min+UI.Safe.GetSize()*FVector2D(.24,.48));
                UI.PointerUp();
                B07_CHECK("drag", UI.Draft.At(HP).bMoved && Health.Bounds.GetCenter().X>UI.View.X*.18);
                Click(E::Form);
                for (int32 I=0; I<3; ++I) { Click(E::Larger); Click(E::Dim); }
                Placed = Position(Health.Panel);
                Choose(Energy); Click(E::Form);
                Choose(Wind); Click(E::Form);
                Choose(Buff); Click(E::Form);
                B07_CHECK("list", Effects.LastForm==1 && Effects.Size.Y>Effects.Size.X);
                Click(E::Form);
                B07_CHECK("grid", Effects.LastForm==2 && Effects.Size.X>Effects.Size.Y && Effects.Badges[3]->IsVisible());
                Choose(Item); Click(E::Display); Click(E::Display);
                Choose(Goal); Click(E::Display);
                Click(E::Preset2);
                B07_CHECK("independent", !Health.LastForm && !UI.Draft.At(HP).bMoved);
                Choose(HP); Click(E::Form); Click(E::Form);
                B07_CHECK("numeric", Health.LastForm==2 && !Health.Segments[1]->IsVisible() && Health.AlternateText->IsVisible());
                Click(E::Preset1);
                B07_CHECK("variant", Shape());
                Click(E::Apply);
                B07_CHECK("apply", !UI.bEditing && !UI.bSaveFailed && !State->bLayoutEditing && !PC.ShouldShowMouseCursor());
                Record();
                PC.ToggleLayoutEdit();
            }
            Click(E::Preset2);
            B07_CHECK("second", UI.Draft.Active==1 && Health.LastForm==2 && UI.Draft.At(Item).Display==EMeadowDisplay::Always);
            Click(E::Preset1);
            B07_CHECK("select_hidden", Choose(Item) && UI.Draft.At(Item).Display==EMeadowDisplay::Hidden &&
                Parts.FindChecked(Item).Panel->IsVisible());
            Click(E::Display);
            B07_CHECK("show_hidden", UI.Draft.At(Item).Display==EMeadowDisplay::Always);
            Choose(HP);
            Click(E::Reset);
            B07_CHECK("reset_one", !Health.LastForm && !UI.Draft.At(HP).bMoved && Circle.LastForm==1);
            Click(E::ResetAll);
            B07_CHECK("reset_all", !Circle.LastForm && !Effects.LastForm && UI.Draft.Presets[1].FindChecked(HP).Form==2);
            Click(E::Cancel);
            B07_CHECK("cancel", Shape() && Placed.Equals(Position(Health.Panel),.1) && !UI.bEditing);
            B07_CHECK("ready_policy", !UI.ReadElement(Item).bShown && !UI.ReadElement(Goal).bShown);
            PC.RebuildMeadowHUD();
            return;
        }
        case 2:
        {
            B07_CHECK("reload", Shape() && (Position(Health.Panel)-Placed).Size()*UI.UIScale<=2);
            for (const auto& Pair : Parts)
            {
                const auto& Part = Pair.Value;
                if (!Part.Panel->IsVisible()) continue;
                const auto Center = Position(Part.Panel);
                const auto Half = Part.Size * (UI.Applied.At(Pair.Key).Scale*.5);
                B07_CHECK("safe_zone", UI.Safe.ExpandBy(1).IsInside(Center-Half) && UI.Safe.ExpandBy(1).IsInside(Center+Half));
            }
            const auto Size = UWidgetLayoutLibrary::GetViewportSize(&PC);
            B07_CHECK("dpi", (UI.View*UI.UIScale-Size).Size()<1 && (Placed-UI.View*FVector2D(.24,.48)).Size()<32);
            Ring = Position(Circle.Panel);
            Circle.Panel->SetVisibility(ESlateVisibility::Collapsed);
            B07_CHECK("released_input", Inject(TEXT("/Game/BossEncounter/Input/IA_BossAttack.IA_BossAttack")));
            return;
        }
        case 3:
        {
            B07_CHECK("attack_resumed", Hero->Blade->AttackId > 0);
            B07_CHECK("tracking_reacquired", Circle.Panel->IsVisible());
            PC.SetControlRotation(PC.GetControlRotation()+FRotator(-35,55,0));
            B07_CHECK("engage", Boss->Attack(false));
            return;
        }
        case 4:
        {
            B07_CHECK("combat_policy", State->bInCombat && UI.ReadElement(Goal).bShown && !UI.ReadElement(Item).bShown);
            B07_CHECK("track", (Position(Circle.Panel)-Ring).Size() > 2);
            PC.ToggleLayoutEdit();
            B07_CHECK("combat_lock", !UI.bEditing);
            B07_CHECK("lethal", Boss->Combat->ApplyHit(Hero,ERTPSDamageKind::Weapon,200,0));
            return;
        }
        default:
            B07_CHECK("end_policy", State->Result==ERTPSDuelResult::Victory && !State->bInCombat && !UI.ReadElement(Goal).bShown);
            Finish(PC,nullptr);
        }
#undef B07_CHECK
    }
};

void StartMeadowLayoutProbe(ARTPSBossPlayerController& PC)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(),TEXT("RTPSHUDTest="),Mode) ||
        (Mode!=TEXT("edit") && Mode!=TEXT("restore") && Mode!=TEXT("recover"))) return;
    auto Probe = MakeShared<FRTPSLayoutProbe>();
    Probe->Mode = Mode;
    PC.GetWorldTimerManager().SetTimer(Probe->Timer, FTimerDelegate::CreateWeakLambda(&PC,[Probe,&PC]()
    {
        // Finish removes this timer's delegate. Keep the probe alive through the whole callback.
        const auto Active = Probe;
        Active->Tick(PC);
    }),.25f,true,.65f);
}
#endif
