#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputMappingContext.h"
#include "Kismet/KismetSystemLibrary.h"

namespace
{
    using Action = EMeadowAction;
    using Reject = EMeadowReject;
    bool IsSpin(Action A) { return A==Action::Spin || A==Action::FocusSpin; }
}

double FMeadowActions::Remaining(Action A, double Now) const
{
    return FMath::Max(0., (IsSpin(A) ? SpinReady : A==Action::Potion ? PotionReady : 0.)-Now);
}

EMeadowReject FMeadowActions::Check(const ARTPSBossPlayerController& PC, Action A) const
{
    const auto* H = Cast<ARTPSHero>(PC.GetPawn());
    const auto* State = PC.GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!H || !State || !PC.Inventory || State->bTransitioning || !State->bEncounterReady || State->Result!=ERTPSDuelResult::Fighting) return Reject::Busy;
    if (State->bLayoutEditing) return Reject::Focus;
    if (A==Action::Empty) return Reject::Empty;
    if (A==Action::Lock) return PC.LockTarget.IsValid() || PC.InRange(State->AshKnight) ? Reject::None : Reject::Target;
    if (A==Action::Potion && !PC.Inventory->Potions()) return Reject::Depleted;
    if (Remaining(A,PC.GetWorld()->GetTimeSeconds())>0) return Reject::Cooldown;
    if (!H->CanStartAction() || H->bCharging || H->Combat->IsGuarding() ||
        (H->Blade->bAttacking && (A!=Action::Light || H->Blade->bQueuedLight ||
        !RTPSStrike::CanChain(H->Blade->Strike,H->Blade->LastPosition)))) return Reject::Busy;
    if ((A==Action::Sword || A==Action::Potion) && !PC.Inventory->CanEdit(PC)) return Reject::Busy;
    if (A==Action::Sword)
    {
        const auto& Bag=PC.Inventory->Bag();
        if (Bag.MainHand.IsNone()) return Bag.Count(FMeadowItem::Sword.Id) ? Reject::None : Reject::Weapon;
        return Bag.Slots.ContainsByPredicate([](const FMeadowStack& S){ return S.Empty(); }) ? Reject::None : Reject::Busy;
    }
    if (A==Action::Potion) return H->Attributes->GetHealth()>=H->Attributes->GetMaxHealth() ? Reject::Full : Reject::None;
    if (!H->Blade->IsEquipped()) return Reject::Weapon;
    const auto Strike = IsSpin(A) ? ERTPSStrike::Spin : A==Action::Heavy ? ERTPSStrike::Heavy : ERTPSStrike::Light;
    if (H->Attributes->GetStamina()<RTPSStrike::Get(Strike).Cost) return Reject::Stamina;
    if (A==Action::FocusSpin && !PC.LockTarget.IsValid() && !PC.InRange(State->AshKnight)) return Reject::Target;
    return Reject::None;
}

EMeadowReject FMeadowActions::Run(ARTPSBossPlayerController& PC, Action A, int32 Slot)
{
    ++Requests;
    Last = Check(PC,A);
    if (Last!=Reject::None) return Last;
    auto* H = CastChecked<ARTPSHero>(PC.GetPawn());
    const double Now = PC.GetWorld()->GetTimeSeconds();
    if (A==Action::Lock) PC.ToggleLock();
    else if (A==Action::Potion || A==Action::Sword)
    {
        if (A==Action::Potion)
        {
            if (!PC.Inventory->Drink(PC,Slot)) return Last=Reject::Busy;
            PotionReady = Now+5.;
        }
        else if (!PC.Inventory->ToggleSword(PC)) return Last=Reject::Busy;
    }
    else
    {
        // A macro has exactly one attack. Its optional lock cannot run on a rejected request.
        const bool Started = A==Action::Light ? H->Blade->RequestLight() :
            H->Blade->StartSwing(IsSpin(A) ? ERTPSStrike::Spin : ERTPSStrike::Heavy);
        if (!Started) return Last=Reject::Busy;
        if (A==Action::FocusSpin && !PC.LockTarget.IsValid()) PC.ToggleLock();
        if (IsSpin(A)) SpinReady = Now+2.5;
        H->GetCharacterMovement()->StopMovementImmediately();
    }
    return Last;
}

bool ARTPSBossPlayerController::IsDirectKey(FKey Key) const
{
    if (Key==EKeys::Tab || Key==EKeys::K || Key==EKeys::I || Key==EKeys::G || Key==EKeys::H) return true;
    const auto* H = Cast<ARTPSHero>(GetPawn());
    bool Used = false;
    if (H && H->GameplayContext)
        H->GameplayContext->ForEachKeyMapping([&](const FEnhancedActionKeyMapping& M){ Used |= M.Key==Key; });
    return Used;
}

void ARTPSBossPlayerController::FlushPressedKeys()
{
    Modifiers.Reset();
    bCtrlTap = false;
    Super::FlushPressedKeys();
}

bool ARTPSBossPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
    if (!MeadowHUD) return Super::InputKey(Params);
    const FKey Key = Params.Key;
    const bool Press = Params.Event==IE_Pressed;
    if (bDemoTitle)
    {
        if (Press && Key==EKeys::Enter) EnterDemo();
        if (Press && Key==EKeys::Q) UKismetSystemLibrary::QuitGame(this,this,EQuitPreference::Quit,false);
        return true;
    }
    if (const auto* State=GetWorld()->GetGameState<ARTPSBossGameState>(); State && State->bTransitioning)
    {
        if (Press && Key==EKeys::Enter)
            if (auto* Mode=GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()) Mode->Director->Skip();
        return true;
    }
    if (ResultInput(Key,Press)) return true;
    if (!MeadowHUD->IsEditingLayout() && Key==EKeys::I)
    {
        if (Press) MeadowHUD->ToggleBag();
        return true;
    }
    if (MeadowHUD->IsEditingLayout() || MeadowHUD->IsClickMode())
    {
        if (Press && Key==EKeys::Tab && MeadowHUD->IsClickMode()) MeadowHUD->SetClickMode(false);
        return true;
    }
    if (Key==EKeys::G && Inventory)
    {
        if (Press) Inventory->Pickup(*this,Inventory->Nearest(*this));
        return true;
    }
    if (Key==EKeys::Tab)
    {
        if (Press) MeadowHUD->SetClickMode(true);
        return true;
    }
    if (Key.IsModifierKey())
    {
        if (Press) Modifiers.Add(Key);
        if (Params.Event==IE_Released) Modifiers.Remove(Key);
        // Left Ctrl is also the original dodge. Only a standalone tap rolls.
        if (Key==EKeys::LeftControl)
        {
            if (Press) bCtrlTap = true;
            if (Params.Event==IE_Released)
            {
                if (bCtrlTap)
                    if (auto* H=Cast<ARTPSHero>(GetPawn())) H->RequestRoll();
                bCtrlTap = false;
            }
            return true;
        }
    }
    else if (Press)
    {
        bCtrlTap = false;
        if (FMeadowKey::Allowed(Key))
        {
            uint8 Mask = 0;
            if (Modifiers.Contains(EKeys::LeftControl) || Modifiers.Contains(EKeys::RightControl)) Mask|=1;
            if (Modifiers.Contains(EKeys::LeftShift) || Modifiers.Contains(EKeys::RightShift)) Mask|=2;
            if (Modifiers.Contains(EKeys::LeftAlt) || Modifiers.Contains(EKeys::RightAlt)) Mask|=4;
            if (MeadowHUD->Hotkey({Key,Mask})) return true;
        }
    }
    return Super::InputKey(Params);
}
