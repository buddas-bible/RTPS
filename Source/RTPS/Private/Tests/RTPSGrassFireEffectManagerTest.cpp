#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

#include "Grass/RTPSGrassFireEffects.h"
#include "Grass/RTPSGrassFireEffectManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectManagerLifecycleTest,
    "RTPS.Grass.FireEffects.Manager.Lifecycle",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectManagerLifecycleTest::RunTest(
    const FString& Parameters )
{
    UNiagaraSystem* System = LoadObject<UNiagaraSystem>(
        nullptr,
        TEXT( "/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire" )
    );

    if( !TestNotNull( TEXT( "Niagara system loaded" ), System ) )
    {
        return false;
    }

#if WITH_EDITOR
    if( System->HasOutstandingCompilationRequests( true ) )
    {
        System->WaitForCompilationComplete( true, false );
    }
#endif

    UWorld* World = UWorld::CreateWorld(
        EWorldType::Game,
        false
    );

    if( !TestNotNull( TEXT( "Test world created" ), World ) )
    {
        return false;
    }

    FRTPSGrassFireEffectManager Manager;

    ON_SCOPE_EXIT
    {
        Manager.Clear();
        World->DestroyWorld( false );
    };

    const auto CollectComponents = [&]()
        {
            TArray<UNiagaraComponent*> Components;

            for( TObjectIterator<UNiagaraComponent> It; It; ++It )
            {
                UNiagaraComponent* Component = *It;

                if( IsValid( Component ) &&
                    Component->IsRegistered() &&
                    Component->GetWorld() == World &&
                    Component->GetAsset() == System )
                {
                    Components.Add( Component );
                }
            }

            return Components;
        };

    FRTPSGrassFireEffectSelection Selection;

    FRTPSGrassFireEffectCell NearEffect;
    NearEffect.Coordinates = FIntPoint( 0, 0 );
    NearEffect.Location = FVector( 50.0, 50.0, 0.0 );

    FRTPSGrassFireEffectGroup FarEffect;
    FarEffect.Coordinates = FIntPoint( 5, 0 );
    FarEffect.Location = FVector( 4050.0, 50.0, 0.0 );
    FarEffect.BurningCellCount = 4;

    Selection.NearEffects.Add( NearEffect );
    Selection.FarEffects.Add( FarEffect );

    // 1. 컴포넌트 생성
    Manager.Update( *World, System, System, Selection );

    const auto InitialComponents = CollectComponents();

    if( !TestEqual(
        TEXT( "Two components created" ),
        InitialComponents.Num(), 2 ) )
    {
        return false;
    }

    // 2. 기존 컴포넌트 재사용
    Manager.Update( *World, System, System, Selection );

    const auto UpdatedComponents = CollectComponents();

    TestEqual(
        TEXT( "Component count remains unchanged" ),
        UpdatedComponents.Num(), 2
    );

    for( UNiagaraComponent* Component : InitialComponents )
    {
        TestTrue(
            TEXT( "Existing component reused" ),
            UpdatedComponents.Contains( Component )
        );
    }

    // 3. 근거리 효과 제거
    Selection.NearEffects.Reset();

    Manager.Update( *World, System, System, Selection );

    const auto RemainingComponents = CollectComponents();

    if( !TestEqual(
        TEXT( "One component remains" ),
        RemainingComponents.Num(), 1 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Far component remains" ),
        RemainingComponents[0]->GetComponentLocation().Equals(
            FarEffect.Location )
    );

    // 4. 전체 효과 제거
    Manager.Clear();

    TestEqual(
        TEXT( "All components removed" ),
        CollectComponents().Num(), 0
    );

    // 5. 중복 초기화
    Manager.Clear();

    TestEqual(
        TEXT( "Repeated clear remains safe" ),
        CollectComponents().Num(), 0
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectManagerVisualModeTest,
    "RTPS.Grass.FireEffects.Manager.VisualMode",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectManagerVisualModeTest::RunTest(
    const FString& Parameters )
{
    UNiagaraSystem* System = LoadObject<UNiagaraSystem>(
        nullptr,
        TEXT( "/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire" )
    );

    if( !TestNotNull( TEXT( "Niagara system loaded" ), System ) )
    {
        return false;
    }

#if WITH_EDITOR
    if( System->HasOutstandingCompilationRequests( true ) )
    {
        System->WaitForCompilationComplete( true, false );
    }
#endif

    UWorld* World = UWorld::CreateWorld(
        EWorldType::Game,
        false
    );

    if( !TestNotNull( TEXT( "Test world created" ), World ) )
    {
        return false;
    }

    FRTPSGrassFireEffectManager Manager;

    ON_SCOPE_EXIT
    {
        Manager.Clear();
        World->DestroyWorld( false );
    };

    const auto FindFarComponent = [&]() -> UNiagaraComponent*
        {
            for( TObjectIterator<UNiagaraComponent> It; It; ++It )
            {
                UNiagaraComponent* Component = *It;

                if( IsValid( Component ) &&
                    Component->IsRegistered() &&
                    Component->GetWorld() == World &&
                    Component->GetAsset() == System &&
                    Component->ComponentHasTag(
                        TEXT( "DistantVegetationFire" ) ) )
                {
                    return Component;
                }
            }

            return nullptr;
        };

    const auto TestSpawnAreaScale = [&](
    UNiagaraComponent& Component,
    const FVector& ExpectedScale )
        {
            bool bIsValid = false;

            const FVector ActualScale = Component.GetVariableVec3(
                TEXT( "User.FireSpawnAreaScale" ),
                bIsValid
            );

            TestTrue(
                TEXT( "FireSpawnAreaScale parameter exists" ),
                bIsValid
            );

            if( bIsValid )
            {
                TestTrue(
                    TEXT( "FireSpawnAreaScale matches expected value" ),
                    ActualScale.Equals( ExpectedScale )
                );
            }
        };

    FRTPSGrassFireEffectSelection Selection;

    FRTPSGrassFireEffectGroup FarEffect;
    FarEffect.Coordinates = FIntPoint( 5, 0 );
    FarEffect.Location = FVector( 4050.0, 50.0, 0.0 );
    FarEffect.BurningCellCount = 4;

    Selection.FarEffects.Add( FarEffect );

    // 1. 기본 표현 모드 확인
    TestTrue(
        TEXT( "Default visual mode is fixed" ),
        Manager.GetVisualMode() ==
            ERTPSGrassFireVisualMode::FixedFlameSize
    );

    Manager.Update( *World, System, System, Selection );

    UNiagaraComponent* Component = FindFarComponent();

    if( !TestNotNull( TEXT( "Far component created" ), Component ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Fixed flame scale" ),
        Component->GetComponentScale().Equals(
            FVector::OneVector )
    );

    TestSpawnAreaScale(
    *Component,
    FVector( 2.0, 2.0, 1.0 )
    );

    // 2. 화염 확대 모드 전환
    Manager.SetVisualMode(
        ERTPSGrassFireVisualMode::ScaledFlameSize
    );

    Manager.Update( *World, System, System, Selection );

    if( !TestTrue(
        TEXT( "Component reused after mode change" ),
        FindFarComponent() == Component ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Scaled flame for four burning cells" ),
        Component->GetComponentScale().Equals(
            FVector( 2.0, 2.0, FMath::Sqrt( 2.0 ) ) )
    );

    TestSpawnAreaScale(
    *Component,
    FVector::OneVector
    );

    // 3. 연소 격자 수 증가 및 최대 크기 제한
    Selection.FarEffects[0].BurningCellCount = 64;

    Manager.Update( *World, System, System, Selection );

    if( !TestTrue(
        TEXT( "Component reused after cell count change" ),
        FindFarComponent() == Component ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Maximum flame scale" ),
        Component->GetComponentScale().Equals(
            FVector( 4.0, 4.0, 2.0 ) )
    );

    TestSpawnAreaScale(
    *Component,
    FVector::OneVector
    );

    // 4. 고정 크기 모드로 복귀
    Manager.SetVisualMode(
        ERTPSGrassFireVisualMode::FixedFlameSize
    );

    Manager.Update( *World, System, System, Selection );

    if( !TestTrue(
        TEXT( "Component reused after restoring fixed mode" ),
        FindFarComponent() == Component ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Flame scale restored" ),
        Component->GetComponentScale().Equals(
            FVector::OneVector )
    );

    TestSpawnAreaScale(
    *Component,
    FVector( 4.0, 4.0, 1.0 )
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectManagerIntensityTest,
    "RTPS.Grass.FireEffects.Manager.Intensity",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectManagerIntensityTest::RunTest(
    const FString& Parameters )
{
    UNiagaraSystem* System = LoadObject<UNiagaraSystem>(
        nullptr,
        TEXT( "/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire" )
    );

    if( !TestNotNull( TEXT( "Niagara system loaded" ), System ) )
    {
        return false;
    }

#if WITH_EDITOR
    if( System->HasOutstandingCompilationRequests( true ) )
    {
        System->WaitForCompilationComplete( true, false );
    }
#endif

    UWorld* World = UWorld::CreateWorld(
        EWorldType::Game,
        false
    );

    if( !TestNotNull( TEXT( "Test world created" ), World ) )
    {
        return false;
    }

    FRTPSGrassFireEffectManager Manager;

    ON_SCOPE_EXIT
    {
        Manager.Clear();
        World->DestroyWorld( false );
    };

    const auto FindNearComponent = [&]() -> UNiagaraComponent*
        {
            for( TObjectIterator<UNiagaraComponent> It; It; ++It )
            {
                UNiagaraComponent* Component = *It;

                if( IsValid( Component ) &&
                    Component->IsRegistered() &&
                    Component->GetWorld() == World &&
                    Component->GetAsset() == System &&
                    !Component->ComponentHasTag(
                        TEXT( "DistantVegetationFire" ) ) )
                {
                    return Component;
                }
            }

            return nullptr;
        };

    FRTPSGrassFireEffectSelection Selection;

    FRTPSGrassFireEffectCell NearEffect;
    NearEffect.Coordinates = FIntPoint( 0, 0 );
    NearEffect.Location = FVector( 50.0, 50.0, 0.0 );
    NearEffect.BurnProgress = 0.0f;

    Selection.NearEffects.Add( NearEffect );

    Manager.Update( *World, System, System, Selection );

    UNiagaraComponent* Component = FindNearComponent();

    if( !TestNotNull( TEXT( "Near component created" ), Component ) )
    {
        return false;
    }

    const auto TestIntensity = [&](
        float BurnProgress,
        float ExpectedIntensity )
        {
            Selection.NearEffects[0].BurnProgress = BurnProgress;

            Manager.Update( *World, System, System, Selection );

            if( !TestTrue(
                TEXT( "Near component reused" ),
                FindNearComponent() == Component ) )
            {
                return;
            }

            bool bIsValid = false;

            const float ActualIntensity = Component->GetVariableFloat(
                TEXT( "User.FireIntensity" ),
                bIsValid
            );

            TestTrue(
                TEXT( "FireIntensity parameter exists" ),
                bIsValid
            );

            if( bIsValid )
            {
                TestTrue(
                    TEXT( "FireIntensity matches expected value" ),
                    FMath::IsNearlyEqual(
                        ActualIntensity,
                        ExpectedIntensity
                    )
                );
            }
        };

    // 정상 범위 검증
    TestIntensity( 0.0f, 1.0f );
    TestIntensity( 0.25f, 0.75f );
    TestIntensity( 0.5f, 0.5f );
    TestIntensity( 0.75f, 0.25f );
    TestIntensity( 1.0f, 0.0f );

    // 범위를 벗어난 입력값 검증
    TestIntensity( -0.5f, 1.0f );
    TestIntensity( 1.5f, 0.0f );

    Selection.NearEffects[0].IntensityScale = 0.4f;
    TestIntensity( 0.5f, 0.2f );

    // 연소 효과 제거
    Selection.NearEffects.Reset();

    Manager.Update( *World, System, System, Selection );

    TestTrue(
        TEXT( "Near component removed" ),
        FindNearComponent() == nullptr
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectManagerWindTest,
    "RTPS.Grass.FireEffects.Manager.Wind",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectManagerWindTest::RunTest(
    const FString& Parameters )
{
    UNiagaraSystem* System = LoadObject<UNiagaraSystem>(
        nullptr,
        TEXT( "/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire" )
    );

    if( !TestNotNull( TEXT( "Niagara system loaded" ), System ) )
    {
        return false;
    }

#if WITH_EDITOR
    if( System->HasOutstandingCompilationRequests( true ) )
    {
        System->WaitForCompilationComplete( true, false );
    }
#endif

    UWorld* World = UWorld::CreateWorld(
        EWorldType::Game,
        false
    );

    if( !TestNotNull( TEXT( "Test world created" ), World ) )
    {
        return false;
    }

    FRTPSGrassFireEffectManager Manager;

    ON_SCOPE_EXIT
    {
        Manager.Clear();
        World->DestroyWorld( false );
    };

    const auto FindComponent = [&]( bool bFar ) -> UNiagaraComponent*
        {
            for( TObjectIterator<UNiagaraComponent> It; It; ++It )
            {
                UNiagaraComponent* Component = *It;

                if( IsValid( Component ) &&
                    Component->IsRegistered() &&
                    Component->GetWorld() == World &&
                    Component->GetAsset() == System &&
                    Component->ComponentHasTag(
                        TEXT( "DistantVegetationFire" ) ) == bFar )
                {
                    return Component;
                }
            }

            return nullptr;
        };

    FRTPSGrassFireEffectSelection Selection;

    FRTPSGrassFireEffectCell NearEffect;
    NearEffect.Coordinates = FIntPoint( 0, 0 );
    NearEffect.Location = FVector( 50.0, 50.0, 0.0 );

    FRTPSGrassFireEffectGroup FarEffect;
    FarEffect.Coordinates = FIntPoint( 5, 0 );
    FarEffect.Location = FVector( 4050.0, 50.0, 0.0 );
    FarEffect.BurningCellCount = 4;

    Selection.NearEffects.Add( NearEffect );
    Selection.FarEffects.Add( FarEffect );

    Manager.Update( *World, System, System, Selection );

    UNiagaraComponent* NearComponent = FindComponent( false );
    UNiagaraComponent* FarComponent = FindComponent( true );

    if( !TestNotNull( TEXT( "Near component created" ), NearComponent ) ||
        !TestNotNull( TEXT( "Far component created" ), FarComponent ) )
    {
        return false;
    }

    const auto TestWindParameter = [&](
        UNiagaraComponent& Component,
        const FVector& ExpectedWind )
        {
            bool bIsValid = false;

            const FVector ActualWind = Component.GetVariableVec3(
                TEXT( "User.WindVelocity" ),
                bIsValid
            );

            TestTrue(
                TEXT( "WindVelocity parameter exists" ),
                bIsValid
            );

            if( bIsValid )
            {
                TestTrue(
                    TEXT( "WindVelocity matches expected value" ),
                    ActualWind.Equals( ExpectedWind )
                );
            }
        };

    const auto TestWind = [&]( const FVector& ExpectedWind )
        {
            Manager.SetWindVelocity( ExpectedWind );

            TestTrue(
                TEXT( "Manager wind velocity matches expected value" ),
                Manager.GetWindVelocity().Equals( ExpectedWind )
            );

            Manager.Update( *World, System, System, Selection );

            if( !TestTrue(
                TEXT( "Near component reused" ),
                FindComponent( false ) == NearComponent ) ||
                !TestTrue(
                    TEXT( "Far component reused" ),
                    FindComponent( true ) == FarComponent ) )
            {
                return;
            }

            TestWindParameter( *NearComponent, ExpectedWind );
            TestWindParameter( *FarComponent, ExpectedWind );
        };

    // 1. 초기 무풍 상태
    TestTrue(
        TEXT( "Default wind velocity is zero" ),
        Manager.GetWindVelocity().IsZero()
    );

    TestWindParameter( *NearComponent, FVector::ZeroVector );
    TestWindParameter( *FarComponent, FVector::ZeroVector );

    // 2. X축 방향 바람
    TestWind( FVector( 110.0, 0.0, 0.0 ) );

    // 3. 바람 방향 변경
    TestWind( FVector( 0.0, -110.0, 0.0 ) );

    // 4. 화염 확대 모드에서 바람 검증
    Manager.SetVisualMode(
        ERTPSGrassFireVisualMode::ScaledFlameSize
    );

    TestWind( FVector( 80.0, 60.0, 0.0 ) );

    // 5. 고정 크기 모드 복귀 및 무풍 상태
    Manager.SetVisualMode(
        ERTPSGrassFireVisualMode::FixedFlameSize
    );

    TestWind( FVector::ZeroVector );

    return true;
}

#endif
