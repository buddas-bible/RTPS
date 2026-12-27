#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"

#include "BossEncounter/RTPSBossHUD.h"
#include "Components/InputComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Game/RTPSRuntimeTest.h"
#include "Serialization/JsonSerializer.h"

ARTPSBossPlayerController::ARTPSBossPlayerController()
{
    MeadowHUDClass = TSoftClassPtr<URTPSBossHUDRoot>(FSoftObjectPath(
        TEXT("/Game/BossEncounter/UI/WBP_BossHUDRoot.WBP_BossHUDRoot_C")));
}

void ARTPSBossPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::K, IE_Pressed, this, &ThisClass::ToggleLayoutEdit);
    InputComponent->BindKey(EKeys::H, IE_Pressed, this, &ThisClass::ToggleMeadowHUD);
}

void ARTPSBossPlayerController::InitializeMeadowHUD(ARTPSHero& Hero, ARTPSAshKnight& Knight)
{
    if (!IsLocalController() || HUDModel) return;
    Inventory=GetGameInstance()->GetSubsystem<URTPSMeadowInventory>();
    Inventory->Enter(*this);
    Inventory->OnClaim.AddUObject(this,&ThisClass::ShowEnding);
    HUDModel = NewObject<URTPSBossHUDModel>(this);
    HUDModel->Start(*this, Hero, Knight);
    RebuildMeadowHUD();
    CaptureMeadowHUD(TEXT("initial"));
#if UE_BUILD_DEVELOPMENT
    extern void StartMeadowLayoutProbe(ARTPSBossPlayerController&);
    extern void StartMeadowHotbarProbe(ARTPSBossPlayerController&);
    if (!RTPSRuntimeTest::Directory().IsEmpty())
    {
        StartMeadowLayoutProbe(*this);
        StartMeadowHotbarProbe(*this);
        extern void StartMeadowInventoryProbe(ARTPSBossPlayerController&);
        StartMeadowInventoryProbe(*this);
        extern void StartRewardProbe(ARTPSBossPlayerController&);
        StartRewardProbe(*this);
    }
#endif
}

void ARTPSBossPlayerController::RefreshInventory()
{
    if (HUDModel && Inventory) HUDModel->Loadout(!Inventory->Bag().MainHand.IsNone(),Inventory->Potions());
}

void ARTPSBossPlayerController::RebuildMeadowHUD()
{
    if (!IsLocalController() || !HUDModel || (MeadowHUD && (MeadowHUD->IsEditingLayout() || MeadowHUD->IsClickMode()))) return;
    const auto Class = MeadowHUDClass.LoadSynchronous();
    if (!Class)
    {
        UE_LOG(LogTemp, Error, TEXT("[BossMeadow] Cannot load WBP_BossHUDRoot"));
        return;
    }
    if (MeadowHUD)
    {
        MeadowHUD->Bind(nullptr);
        MeadowHUD->RemoveFromParent();
    }
    MeadowHUD = CreateWidget<URTPSBossHUDRoot>(this, Class);
    if (!MeadowHUD) return;
    MeadowHUD->AddToPlayerScreen();
    MeadowHUD->Bind(HUDModel);
    MeadowHUD->SetVisibility(GetHUD() && !GetHUD()->bShowHUD ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void ARTPSBossPlayerController::ToggleLayoutEdit()
{
    if (!MeadowHUD) return;
    if (MeadowHUD->IsEditingLayout()) MeadowHUD->EndLayoutEdit(false);
    else MeadowHUD->BeginLayoutEdit();
}

void ARTPSBossPlayerController::ToggleMeadowHUD()
{
    if (auto* HUD = GetHUD()) HUD->ShowHUD();
}

void ARTPSDuelHUD::ShowHUD()
{
    auto* PC = Cast<ARTPSBossPlayerController>(GetOwningPlayerController());
    if (PC && PC->MeadowHUD && (PC->MeadowHUD->IsEditingLayout() || PC->MeadowHUD->IsClickMode())) return;
    Super::ShowHUD();
    if (PC && PC->MeadowHUD)
        PC->MeadowHUD->SetVisibility(bShowHUD ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void ARTPSBossPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    if (MeadowHUD)
    {
        if (MeadowHUD->IsEditingLayout()) MeadowHUD->EndLayoutEdit(false);
        if (MeadowHUD->IsClickMode()) MeadowHUD->SetClickMode(false);
        MeadowHUD->Bind(nullptr);
        MeadowHUD->RemoveFromParent();
        MeadowHUD = nullptr;
    }
    if (HUDModel)
    {
        HUDModel->Stop();
        HUDModel = nullptr;
    }
    Super::EndPlay(Reason);
}

void ARTPSBossPlayerController::CaptureMeadowHUD(FName Step)
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !MeadowHUD || !HUDModel) return;
    const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!State) return;
    const auto Elements = MakeShared<FJsonObject>();
    for (const auto& Pair : HUDModel->Values)
    {
        const auto Reading = MeadowHUD->ReadElement(Pair.Key);
        auto Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("value"), Reading.Value);
        Row->SetNumberField(TEXT("maximum"), Reading.Maximum);
        Row->SetNumberField(TEXT("fraction"), Reading.Fraction);
        Row->SetBoolField(TEXT("visible"), Reading.bShown);
        Row->SetStringField(TEXT("text"), Reading.Text);
        Elements->SetObjectField(Pair.Key.ToString(), Row);
    }
    FString Data;
    auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Data);
    FJsonSerializer::Serialize(Elements, Writer);
    RTPSRuntimeTest::Emit(TEXT("hud_snapshot"), {
        {TEXT("attempt_id"), State->AttemptId.ToString()}, {TEXT("step"), Step.ToString()},
        {TEXT("seq"), LexToString(++HUDSequence)}, {TEXT("seconds"), LexToString(GetWorld()->GetTimeSeconds())},
        {TEXT("enabled"), LexToString(MeadowHUD->IsVisible())}, {TEXT("logs"), LexToString(HUDModel->LogCount)},
        {TEXT("elements"), Data}});
}
