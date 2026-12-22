#if WITH_DEV_AUTOMATION_TESTS

#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRTPSCombatTest, "RTPS.Boss.Combat.Resources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FRTPSCombatTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Test world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* A = World->SpawnActor<ARTPSHero>();
    auto* B = World->SpawnActor<ARTPSAshKnight>(FVector(500,0,0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Hero"), A) || !TestNotNull(TEXT("Knight"), B)) return false;
    A->Combat->InitializeCombat(A);
    B->Combat->InitializeCombat(B);
    auto* Stats = B->Attributes.Get();
    auto* Target = B->Combat.Get();
    TestTrue(TEXT("Weapon damage"), Target->ApplyHit(A, ERTPSDamageKind::Weapon, 30, 0));
    TestEqual(TEXT("HP"), Stats->GetHealth(), 70.f);
    Target->Restore(50, 0);
    TestEqual(TEXT("Heal capped"), Stats->GetHealth(), 100.f);
    A->Attributes->SetAttackBonus(5);
    Stats->SetDefenseBonus(3);
    Target->ApplyHit(A, ERTPSDamageKind::Weapon, 10, 0);
    TestEqual(TEXT("Attack and defense"), Stats->GetHealth(), 88.f);
    Target->ApplyHit(nullptr, ERTPSDamageKind::Fire, 10, 0);
    TestEqual(TEXT("Environmental fire has no attacker"), Stats->GetHealth(), 81.f);
    TestFalse(TEXT("No negative damage"), Target->ApplyHit(A, ERTPSDamageKind::Weapon, -30, 0));
    TestFalse(TEXT("No implicit healing"), Target->ApplyHit(nullptr, ERTPSDamageKind::Weapon, 2, 0));
    TestEqual(TEXT("Source untouched"), A->Attributes->GetHealth(), 100.f);
    Stats->SetMaxMana(25);
    TestEqual(TEXT("Max lowered"), Stats->GetMana(), 25.f);
    TestTrue(TEXT("Special"), Target->TryPayAction(ERTPSActionCost::Special));
    TestFalse(TEXT("MP depleted"), Target->TryPayAction(ERTPSActionCost::Special));
    Target->ApplyHit(A, ERTPSDamageKind::Weapon, 0, 100);
    TestTrue(TEXT("Poise break only"), Target->IsStaggered() && !Target->IsDead());
    TestEqual(TEXT("Poise-only hit never gets attack bonus"), Stats->GetHealth(), 81.f);
    Target->ApplyHit(A, ERTPSDamageKind::Weapon, 120, 0);
    TestTrue(TEXT("Death supersedes stagger"), Target->IsDead() && !Target->IsStaggered());
    TestEqual(TEXT("Zero HP"), Stats->GetHealth(), 0.f);
    TestFalse(TEXT("Death is final"), Target->Restore(50, 0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRTPSStrikeTest, "RTPS.Boss.Combat.Windows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FRTPSStrikeTest::RunTest(const FString& Parameters)
{
    using namespace RTPSStrike;
    using E = ERTPSStrike;
    using D = ERTPSDefense;
    TestFalse(TEXT("Early tap"), CanChain(E::Light, .239f));
    TestTrue(TEXT("Queue at opening"), CanChain(E::Light, .24f));
    TestTrue(TEXT("Queue at closing"), CanChain(E::ReturnCut, .68f));
    TestFalse(TEXT("Late tap"), CanChain(E::ReturnCut, .681f));
    TestFalse(TEXT("No fourth hit"), CanChain(E::Finisher, .5f));
    TestFalse(TEXT("Committed spin"), CanCancel(E::Spin, .99f));
    TestTrue(TEXT("Cancel recovery"), CanCancel(E::Spin, 1.f));
    TestTrue(TEXT("Charged slam"), Get(E::Charged).bSlam && Get(E::Charged).Damage > Get(E::Heavy).Damage);
    TestEqual(TEXT("Just in front"), Defend(false,false,0,true,.5f,ParryWindow,true,10), D::Parry);
    TestEqual(TEXT("Side exposed"), Defend(false,false,0,true,.49f,0,true,100), D::Hit);
    TestEqual(TEXT("Smash"), Defend(false,false,0,true,1,0,Get(E::Smash).bParryable,100), D::Guard);
    TestEqual(TEXT("Exhausted"), Defend(false,false,0,true,1,.17f,true,GuardCost), D::GuardBreak);
    TestEqual(TEXT("Last perfect instant"), Defend(true,true,PerfectWindow,true,1,0,true,100), D::PerfectDodge);
    TestEqual(TEXT("Ordinary roll"), Defend(true,true,.15f,false,0,0,true,100), D::Dodge);
    TestEqual(TEXT("Non-roll immunity"), Defend(true,false,0,false,0,0,true,100), D::Dodge);
    return true;
}

#endif
