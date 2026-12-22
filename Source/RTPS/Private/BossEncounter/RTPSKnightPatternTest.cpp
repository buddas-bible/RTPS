#if WITH_DEV_AUTOMATION_TESTS
#include "BossEncounter/RTPSKnightPatterns.h"
#include "Game/RTPSRuntimeTest.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRTPSKnightPatternTest,"RTPS.Boss.Patterns.Selection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FRTPSKnightPatternTest::RunTest(const FString& Parameters)
{
    auto* Data=LoadObject<URTPSKnightEncounter>(nullptr,TEXT("/Game/BossEncounter/Patterns/DA_Encounter.DA_Encounter"));
    if (!TestTrue(TEXT("Load encounter"),Data && Data->PatternSet && Data->PatternSet->IsUsable()))
    {
        RTPSRuntimeTest::Emit(TEXT("pattern_unit"),{{TEXT("result"),TEXT("FAIL")},{TEXT("step"),TEXT("data")}});
        return false;
    }
    const auto& Set=*Data->PatternSet;
    FRandomStream A(Data->Seed), B(Data->Seed);
    TSet<int32> Seen;
    int32 Last=INDEX_NONE;
    FString Sequence;
    for (int32 I=0; I<256; ++I)
    {
        const int32 Phase=I<128 ? 1 : 2;
        const float D=I%4<2 ? 140 : 340;
        const int32 Left=Set.Choose(A,Phase,D,0,Last);
        const int32 Right=Set.Choose(B,Phase,D,0,Last);
        TestEqual(TEXT("Replay"),Left,Right);
        if (!TestTrue(TEXT("Eligible"),Set.Patterns.IsValidIndex(Left))) break;
        const auto& P=Set.Patterns[Left];
        TestTrue(TEXT("Phase"),P.Phase==0 || P.Phase==Phase);
        TestTrue(TEXT("Distance"),P.NearCm<=D && P.FarCm>=D);
        TestNotEqual(TEXT("Variety"),Left,Last);
        Seen.Add(Left);
        Last=Left;
        if (I<12) Sequence+=FString::FromInt(Left);
    }
    TestEqual(TEXT("All patterns reached"),Seen.Num(),9);
    TestEqual(TEXT("Outside reach"),Set.Choose(A,2,1200,0,-1),INDEX_NONE);
    TestEqual(TEXT("Outside cone"),Set.Choose(A,1,360,155,-1),INDEX_NONE);
    TestTrue(TEXT("Critical tempo"),Data->CriticalChainChance>Data->ChainChance &&
        Data->CriticalGustSeconds<Data->GustSeconds);
    int32 Regular=0,Critical=0;
    for (int32 I=0; I<1000; ++I)
    {
        const float Roll=A.FRand();
        Regular+=Roll<Data->ChainChance;
        Critical+=Roll<Data->CriticalChainChance;
    }
    TestTrue(TEXT("Critical chains increase on identical rolls"),Critical>Regular);
    for (const auto& P : Set.Patterns)
    {
        const bool Parried=RTPSStrike::Defend(false,false,0,true,1,.01f,P.bParryable,100)==ERTPSDefense::Parry;
        TestEqual(TEXT("Parry data"),Parried,P.bParryable);
    }
    RTPSRuntimeTest::Emit(TEXT("pattern_unit"),{{TEXT("result"),HasAnyErrors()?TEXT("FAIL"):TEXT("PASS")},
        {TEXT("seed"),LexToString(Data->Seed)},{TEXT("picks"),TEXT("256")},{TEXT("unique"),LexToString(Seen.Num())},
        {TEXT("prefix"),Sequence},{TEXT("chain_trials"),TEXT("1000")},
        {TEXT("normal_chains"),LexToString(Regular)},{TEXT("critical_chains"),LexToString(Critical)}});
    return !HasAnyErrors();
}
#endif
