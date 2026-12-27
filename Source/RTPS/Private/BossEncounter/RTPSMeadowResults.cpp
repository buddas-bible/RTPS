#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "Kismet/KismetSystemLibrary.h"

const FMeadowResult* ARTPSBossPlayerController::ActiveResult() const
{
    const auto* State=GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!State || !Inventory || State->bTransitioning) return nullptr;
    if (State->Result!=ERTPSDuelResult::Fighting)
    {
        if (const auto* Saved=Inventory->Receipt(State->AttemptId)) return Saved;
        return &State->Summary;
    }
    return Reviewing.IsValid() && !State->bInCombat ? Inventory->Receipt(Reviewing) : nullptr;
}

void ARTPSBossPlayerController::ShowEnding(FGuid Id)
{
    if (const auto* Active=ActiveResult(); Active && Active->Attempt==Id && Active->bClaimed)
    {
        bEnding=true;
        RTPSRuntimeTest::Emit(TEXT("reward_received"),{{TEXT("attempt_id"),Id.ToString()}});
    }
}

bool ARTPSBossPlayerController::ResultInput(FKey Key,bool bPress)
{
    const auto* State=GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!State || !Inventory) return false;
    if (State->bInCombat) Reviewing.Invalidate();
    const bool Field=State->Result==ERTPSDuelResult::Fighting;
    if (Field && Key==EKeys::Home && !State->bInCombat && !MeadowHUD->IsClickMode() && !MeadowHUD->IsEditingLayout())
    {
        if (!bPress) return true;
        if (Reviewing.IsValid()) Reviewing.Invalidate();
        else if (const auto* Last=Inventory->LatestResult(); Last && MeadowHUD->IsVisible() && Inventory->CanEdit(*this))
        {
            FlushPressedKeys();
            Reviewing=Last->Attempt;
        }
        ClaimState=EMeadowClaim::Ready;
        bEnding=false;
        return true;
    }
    const auto* Active=ActiveResult();
    if (!Active) return false;
    if (!bPress) return true;
    const FGuid Id=Active->Attempt;
    if (!Field && State->Result==ERTPSDuelResult::Victory && !Inventory->Receipt(Id) &&
        !Inventory->RecordVictory(State->Summary))
    {
        ClaimState=EMeadowClaim::SaveFailed;
        return true;
    }
    if (Key==EKeys::Enter && State->Result!=ERTPSDuelResult::Defeat)
    {
        if (Inventory->Receipt(Id)->bClaimed) bEnding=true;
        else ClaimState=Inventory->Claim(*this,Id);
    }
    else if (Key==EKeys::BackSpace) bEnding=false;
    else if (!Field && Key==EKeys::R) GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()->Retry();
    else if (Key==EKeys::Q) UKismetSystemLibrary::QuitGame(this,this,EQuitPreference::Quit,false);
    return true;
}
