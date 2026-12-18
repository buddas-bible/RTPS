#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "Grass/RTPSGrassState.h"
#include "Grass/RTPSGrassRendering.h"
#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassFire.h"
#include "Grass/RTPSGrassStumpSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingResolveCellTest,
    "RTPS.Grass.Rendering.ResolveCell",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingResolveCellTest::RunTest( const FString& Parameters )
{
    FRTPSGrassState GrassState;

    const FIntPoint Coordinates( 0, 0 );

    FRTPSGrassStateCell State;
    FRTPSGrassRenderCell Result;

    // 상태 데이터 없음
    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Default scorch" ), Result.ScorchAmount, 0.0f );
    TestFalse( TEXT( "Default is not consumed" ), Result.bConsumed );

    // 주변 열에 의한 그을림
    State.FireState = ERTPSGrassFireState::Unburned;
    State.ScorchAmount = 0.5f;

    GrassState.SetCell( Coordinates, State );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Partial scorch" ), Result.ScorchAmount, 0.5f );
    TestFalse( TEXT( "Scorched grass remains" ), Result.bConsumed );

    // 연소 중
    State.FireState = ERTPSGrassFireState::Burning;
    State.ScorchAmount = 1.0f;

    GrassState.SetCell( Coordinates, State );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Burning grass scorch" ), Result.ScorchAmount, 1.0f );
    TestFalse( TEXT( "Burning grass remains" ), Result.bConsumed );

    // 소화
    State.FireState = ERTPSGrassFireState::Extinguished;

    GrassState.SetCell( Coordinates, State );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Extinguished grass scorch" ), Result.ScorchAmount, 1.0f );
    TestFalse( TEXT( "Extinguished grass remains" ), Result.bConsumed );

    // 일반 잔디 연소 완료
    State.FireState = ERTPSGrassFireState::Burned;
    State.BurnProgress = 1.0f;

    GrassState.SetCell( Coordinates, State );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Burned grass scorch" ), Result.ScorchAmount, 1.0f );
    TestFalse( TEXT( "Burned grass remains" ), Result.bConsumed );

    // 마른 잔디 연소 완료
    State.FireState = ERTPSGrassFireState::Consumed;

    GrassState.SetCell( Coordinates, State );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Consumed grass scorch" ), Result.ScorchAmount, 1.0f );
    TestTrue( TEXT( "Consumed grass is removed" ), Result.bConsumed );

    // 상태 초기화
    GrassState.RemoveCell( Coordinates );

    Result = FRTPSGrassRendering::ResolveCell( GrassState, Coordinates );

    TestEqual( TEXT( "Reset scorch" ), Result.ScorchAmount, 0.0f );
    TestFalse( TEXT( "Reset consumed flag" ), Result.bConsumed );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingApplyScorchTest,
    "RTPS.Grass.Rendering.ApplyScorch",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingApplyScorchTest::RunTest( const FString& Parameters )
{
    UInstancedStaticMeshComponent* Component =
        NewObject<UInstancedStaticMeshComponent>();

    if( !TestNotNull( TEXT( "ISM component" ), Component ) )
    {
        return false;
    }

    Component->SetNumCustomDataFloats( 3 );

    const int32 InstanceIndex =
        Component->AddInstance( FTransform::Identity );

    if( !TestEqual( TEXT( "Instance index" ), InstanceIndex, 0 ) )
    {
        return false;
    }

    if( !TestEqual( TEXT( "Custom data count" ),
        Component->PerInstanceSMCustomData.Num(), 3 ) )
    {
        return false;
    }

    // 기존 Custom Data 설정
    Component->SetCustomDataValue( InstanceIndex, 0, 0.25f, false );
    Component->SetCustomDataValue( InstanceIndex, 1, 0.75f, false );

    // 부분 그을림
    TestTrue(
        TEXT( "Apply partial scorch" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, InstanceIndex, 0.5f )
    );

    TestEqual(
        TEXT( "Partial scorch value" ),
        Component->PerInstanceSMCustomData[2],
        0.5f
    );

    // 완전 그을림
    TestTrue(
        TEXT( "Apply full scorch" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, InstanceIndex, 1.0f )
    );

    TestEqual(
        TEXT( "Full scorch value" ),
        Component->PerInstanceSMCustomData[2],
        1.0f
    );

    // 기존 Custom Data 유지
    TestEqual(
        TEXT( "Channel 0 remains unchanged" ),
        Component->PerInstanceSMCustomData[0],
        0.25f
    );

    TestEqual(
        TEXT( "Channel 1 remains unchanged" ),
        Component->PerInstanceSMCustomData[1],
        0.75f
    );

    // 상한 제한
    TestTrue(
        TEXT( "Apply excessive scorch" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, InstanceIndex, 2.0f )
    );

    TestEqual(
        TEXT( "Scorch upper clamp" ),
        Component->PerInstanceSMCustomData[2],
        1.0f
    );

    // 하한 제한 및 그을림 초기화
    TestTrue(
        TEXT( "Apply negative scorch" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, InstanceIndex, -1.0f )
    );

    TestEqual(
        TEXT( "Scorch lower clamp" ),
        Component->PerInstanceSMCustomData[2],
        0.0f
    );

    // 잘못된 인스턴스 인덱스
    TestFalse(
        TEXT( "Negative instance index" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, -1, 1.0f )
    );

    TestFalse(
        TEXT( "Invalid instance index" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, 1, 1.0f )
    );

    // Custom Data 채널 부족
    Component->SetNumCustomDataFloats( 2 );

    TestFalse(
        TEXT( "Missing scorch channel" ),
        FRTPSGrassRendering::ApplyScorch(
            *Component, InstanceIndex, 1.0f )
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingRemoveConsumedTest,
    "RTPS.Grass.Rendering.RemoveConsumedInstances",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingRemoveConsumedTest::RunTest( const FString& Parameters )
{
    UInstancedStaticMeshComponent* Component =
        NewObject<UInstancedStaticMeshComponent>();

    if( !TestNotNull( TEXT( "ISM component" ), Component ) )
    {
        return false;
    }

    Component->SetNumCustomDataFloats( 3 );

    // 인스턴스 6개 생성
    for( int32 Index = 0; Index < 6; ++Index )
    {
        const FVector Location( Index * 100.0, 0.0, 0.0 );

        const int32 InstanceIndex =
            Component->AddInstance( FTransform( Location ) );

        if( !TestEqual( TEXT( "Created instance index" ), InstanceIndex, Index ) )
        {
            return false;
        }

        Component->SetCustomDataValue( InstanceIndex, 0, Index + 10.0f, false );
        Component->SetCustomDataValue( InstanceIndex, 1, Index + 20.0f, false );
        Component->SetCustomDataValue( InstanceIndex, 2, Index / 8.0f, false );
    }

    // 빈 배열
    TestTrue(
        TEXT( "Empty removal succeeds" ),
        FRTPSGrassRendering::RemoveConsumedInstances(
            *Component, TArray<int32>{} )
    );

    TestEqual(
        TEXT( "Empty removal preserves instances" ),
        Component->GetInstanceCount(),
        6
    );

    // 잘못된 인덱스
    TestFalse(
        TEXT( "Out of range index is rejected" ),
        FRTPSGrassRendering::RemoveConsumedInstances(
            *Component, TArray<int32>{ 1, 6 } )
    );

    TestEqual(
        TEXT( "Invalid removal preserves instances" ),
        Component->GetInstanceCount(),
        6
    );

    TestFalse(
        TEXT( "Negative index is rejected" ),
        FRTPSGrassRendering::RemoveConsumedInstances(
            *Component, TArray<int32>{ 2, -1 } )
    );

    TestEqual(
        TEXT( "Negative index preserves instances" ),
        Component->GetInstanceCount(),
        6
    );

    // 정렬되지 않은 중복 인덱스 제거
    TestTrue(
        TEXT( "Remove consumed instances" ),
        FRTPSGrassRendering::RemoveConsumedInstances(
            *Component, TArray<int32>{ 4, 1, 4, 3 } )
    );

    if( !TestEqual( TEXT( "Remaining instance count" ),
        Component->GetInstanceCount(), 3 ) )
    {
        return false;
    }

    if( !TestEqual( TEXT( "Remaining custom data count" ),
        Component->PerInstanceSMCustomData.Num(), 9 ) )
    {
        return false;
    }

    // 남아 있어야 하는 원본 인스턴스
    TSet<int32> ExpectedRemaining = { 0, 2, 5 };

    for( int32 Index = 0; Index < Component->GetInstanceCount(); ++Index )
    {
        FTransform Transform;

        if( !TestTrue(
            TEXT( "Get remaining instance transform" ),
            Component->GetInstanceTransform( Index, Transform, false ) ) )
        {
            return false;
        }

        const FVector Location = Transform.GetLocation();

        const int32 OriginalIndex =
            FMath::RoundToInt( Location.X / 100.0 );

        TestTrue(
            TEXT( "Expected instance remains" ),
            ExpectedRemaining.Remove( OriginalIndex ) == 1
        );

        TestTrue(
            TEXT( "Instance location is preserved" ),
            Location.Equals(
                FVector( OriginalIndex * 100.0, 0.0, 0.0 ) )
        );

        const int32 DataIndex = Index * 3;

        TestEqual(
            TEXT( "Channel 0 is preserved" ),
            Component->PerInstanceSMCustomData[DataIndex],
            OriginalIndex + 10.0f
        );

        TestEqual(
            TEXT( "Channel 1 is preserved" ),
            Component->PerInstanceSMCustomData[DataIndex + 1],
            OriginalIndex + 20.0f
        );

        TestEqual(
            TEXT( "Scorch channel is preserved" ),
            Component->PerInstanceSMCustomData[DataIndex + 2],
            OriginalIndex / 8.0f
        );
    }

    TestTrue(
        TEXT( "All expected instances remain" ),
        ExpectedRemaining.IsEmpty()
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingApplyInstancesTest,
    "RTPS.Grass.Rendering.ApplyInstances",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingApplyInstancesTest::RunTest( const FString& Parameters )
{
    UInstancedStaticMeshComponent* Component =
        NewObject<UInstancedStaticMeshComponent>();

    if( !TestNotNull( TEXT( "ISM component" ), Component ) )
    {
        return false;
    }

    Component->SetNumCustomDataFloats( 3 );

    // 인스턴스 5개 생성
    for( int32 Index = 0; Index < 5; ++Index )
    {
        const FVector Location( Index * 100.0, 0.0, 0.0 );

        const int32 InstanceIndex =
            Component->AddInstance( FTransform( Location ) );

        if( !TestEqual( TEXT( "Created instance index" ), InstanceIndex, Index ) )
        {
            return false;
        }

        Component->SetCustomDataValue( Index, 0, Index + 10.0f, false );
        Component->SetCustomDataValue( Index, 1, Index + 20.0f, false );
        Component->SetCustomDataValue( Index, 2, 0.25f, false );
    }

    TMap<int32, FRTPSGrassRenderCell> InstanceUpdates;

    // 빈 갱신 요청
    TestTrue(
        TEXT( "Empty update succeeds" ),
        FRTPSGrassRendering::ApplyInstances( *Component, InstanceUpdates )
    );

    // 잘못된 인덱스가 포함된 갱신 요청
    InstanceUpdates.Add( 0, FRTPSGrassRenderCell{ 1.0f, false } );
    InstanceUpdates.Add( 1, FRTPSGrassRenderCell{ 1.0f, true } );
    InstanceUpdates.Add( 5, FRTPSGrassRenderCell{ 1.0f, false } );

    TestFalse(
        TEXT( "Invalid update is rejected" ),
        FRTPSGrassRendering::ApplyInstances( *Component, InstanceUpdates )
    );

    if( !TestEqual( TEXT( "Invalid update preserves instances" ),
        Component->GetInstanceCount(), 5 ) )
    {
        return false;
    }

    TestEqual(
        TEXT( "Invalid update preserves scorch" ),
        Component->PerInstanceSMCustomData[2],
        0.25f
    );

    InstanceUpdates.Reset();

    // 정상 갱신 요청
    InstanceUpdates.Add( 0, FRTPSGrassRenderCell{ 0.0f, false } );
    InstanceUpdates.Add( 1, FRTPSGrassRenderCell{ 1.0f, true } );
    InstanceUpdates.Add( 2, FRTPSGrassRenderCell{ 0.5f, false } );
    InstanceUpdates.Add( 4, FRTPSGrassRenderCell{ 1.0f, false } );

    if( !TestTrue(
        TEXT( "Batch rendering update succeeds" ),
        FRTPSGrassRendering::ApplyInstances( *Component, InstanceUpdates ) ) )
    {
        return false;
    }

    if( !TestEqual( TEXT( "Remaining instance count" ),
        Component->GetInstanceCount(), 4 ) )
    {
        return false;
    }

    if( !TestEqual( TEXT( "Remaining custom data count" ),
        Component->PerInstanceSMCustomData.Num(), 12 ) )
    {
        return false;
    }

    TMap<int32, float> ExpectedScorch;

    ExpectedScorch.Add( 0, 0.0f );
    ExpectedScorch.Add( 2, 0.5f );
    ExpectedScorch.Add( 3, 0.25f );
    ExpectedScorch.Add( 4, 1.0f );

    // 제거 이후 남은 인스턴스 검증
    for( int32 Index = 0; Index < Component->GetInstanceCount(); ++Index )
    {
        FTransform Transform;

        if( !TestTrue(
            TEXT( "Get instance transform" ),
            Component->GetInstanceTransform( Index, Transform, false ) ) )
        {
            return false;
        }

        const int32 OriginalIndex =
            FMath::RoundToInt( Transform.GetLocation().X / 100.0 );

        const float* ScorchAmount =
            ExpectedScorch.Find( OriginalIndex );

        if( !TestNotNull( TEXT( "Expected remaining instance" ), ScorchAmount ) )
        {
            return false;
        }

        const int32 DataIndex = Index * 3;

        TestEqual(
            TEXT( "Channel 0 is preserved" ),
            Component->PerInstanceSMCustomData[DataIndex],
            OriginalIndex + 10.0f
        );

        TestEqual(
            TEXT( "Channel 1 is preserved" ),
            Component->PerInstanceSMCustomData[DataIndex + 1],
            OriginalIndex + 20.0f
        );

        TestEqual(
            TEXT( "Scorch value is correct" ),
            Component->PerInstanceSMCustomData[DataIndex + 2],
            *ScorchAmount
        );

        ExpectedScorch.Remove( OriginalIndex );
    }

    TestTrue(
        TEXT( "All expected instances verified" ),
        ExpectedScorch.IsEmpty()
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingCollectInstanceUpdatesTest,
    "RTPS.Grass.Rendering.CollectInstanceUpdates",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingCollectInstanceUpdatesTest::RunTest( const FString& Parameters )
{
    UInstancedStaticMeshComponent* Component =
        NewObject<UInstancedStaticMeshComponent>();

    if( !TestNotNull( TEXT( "ISM component" ), Component ) )
    {
        return false;
    }

    Component->SetWorldLocation( FVector( 200.0, -100.0, 0.0 ) );

    const FVector LocalLocations[] =
    {
        FVector( -250.0, 150.0, 0.0 ),
        FVector( -210.0, 150.0, 0.0 ),
        FVector( -200.0, 150.0, 0.0 ),
        FVector( -100.0, 150.0, 0.0 ),
        FVector( 0.0, 150.0, 0.0 )
    };

    for( int32 Index = 0; Index < 5; ++Index )
    {
        const int32 InstanceIndex =
            Component->AddInstance(
                FTransform( LocalLocations[Index] ), false );

        if( !TestEqual( TEXT( "Created instance index" ), InstanceIndex, Index ) )
        {
            return false;
        }
    }

    // 컴포넌트 위치가 월드 좌표에 반영되는지 확인
    FTransform WorldTransform;

    if( !TestTrue(
        TEXT( "Get world transform" ),
        Component->GetInstanceTransform( 0, WorldTransform, true ) ) )
    {
        return false;
    }

    if( !TestTrue(
        TEXT( "Component transform is applied" ),
        WorldTransform.GetLocation().Equals(
            FVector( -50.0, 50.0, 0.0 ) ) ) )
    {
        return false;
    }

    FRTPSGrassState GrassState;

    const FIntPoint ScorchedCell( -1, 0 );
    const FIntPoint ConsumedCell( 0, 0 );
    const FIntPoint ResetCell( 1, 0 );
    const FIntPoint UnchangedCell( 2, 0 );

    FRTPSGrassStateCell State;

    // 부분적으로 그을린 격자
    State.FireState = ERTPSGrassFireState::Unburned;
    State.ScorchAmount = 0.5f;

    GrassState.SetCell( ScorchedCell, State );

    // 완전히 연소된 격자
    State.FireState = ERTPSGrassFireState::Consumed;
    State.ScorchAmount = 1.0f;
    State.BurnProgress = 1.0f;

    GrassState.SetCell( ConsumedCell, State );

    // 초기화할 격자
    State.FireState = ERTPSGrassFireState::Unburned;
    State.ScorchAmount = 0.5f;
    State.BurnProgress = 0.0f;

    GrassState.SetCell( ResetCell, State );
    GrassState.RemoveCell( ResetCell );

    // 변경 대상에서 제외할 격자
    GrassState.SetCell( UnchangedCell, State );

    TSet<FIntPoint> DirtyCells =
    {
        ScorchedCell,
        ConsumedCell,
        ResetCell
    };

    TMap<int32, FRTPSGrassRenderCell> InstanceUpdates;

    // 이전 수집 결과가 남아 있는 상황
    InstanceUpdates.Add( 99, FRTPSGrassRenderCell{} );

    FRTPSGrassRendering::CollectInstanceUpdates(
        *Component,
        GrassState,
        DirtyCells,
        InstanceUpdates
    );

    TestEqual(
        TEXT( "Four instances require updates" ),
        InstanceUpdates.Num(),
        4
    );

    TestFalse(
        TEXT( "Previous collection is cleared" ),
        InstanceUpdates.Contains( 99 )
    );

    TestFalse(
        TEXT( "Unchanged instance is excluded" ),
        InstanceUpdates.Contains( 4 )
    );

    // 수집된 렌더링 상태 검증
    for( int32 Index = 0; Index < 4; ++Index )
    {
        const FRTPSGrassRenderCell* Result =
            InstanceUpdates.Find( Index );

        if( !TestNotNull( TEXT( "Expected instance update" ), Result ) )
        {
            return false;
        }

        const float ExpectedScorch =
            Index < 2 ? 0.5f :
            Index == 2 ? 1.0f : 0.0f;

        TestEqual(
            TEXT( "Collected scorch amount" ),
            Result->ScorchAmount,
            ExpectedScorch
        );

        TestEqual(
            TEXT( "Collected consumed flag" ),
            Result->bConsumed,
            Index == 2
        );
    }

    // 변경 대상이 없는 경우
    DirtyCells.Reset();

    FRTPSGrassRendering::CollectInstanceUpdates(
        *Component,
        GrassState,
        DirtyCells,
        InstanceUpdates
    );

    TestEqual(
        TEXT( "Empty dirty cells produce no updates" ),
        InstanceUpdates.Num(),
        0
    );

    TestEqual(
        TEXT( "Collection does not remove instances" ),
        Component->GetInstanceCount(),
        5
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingIntegrationTest,
    "RTPS.Grass.Rendering.Integration",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingIntegrationTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint DryCell( 0, 0 );
    const FIntPoint NormalCell( 1, 0 );
    const FIntPoint UnaffectedCell( 5, 0 );

    FRTPSGrassMapCell MapCell;

    MapCell.Type = ERTPSGrassType::Dry;
    GrassMap.SetCell( DryCell, MapCell );

    MapCell.Type = ERTPSGrassType::Normal;
    GrassMap.SetCell( NormalCell, MapCell );
    GrassMap.SetCell( UnaffectedCell, MapCell );

    UInstancedStaticMeshComponent* Component =
        NewObject<UInstancedStaticMeshComponent>();

    if( !TestNotNull( TEXT( "ISM component" ), Component ) )
    {
        return false;
    }

    Component->SetNumCustomDataFloats( 3 );

    const double Locations[] = { 25.0, 75.0, 150.0, 550.0 };

    for( const double X : Locations )
    {
        Component->AddInstance(
            FTransform( FVector( X, 50.0, 0.0 ) ), false );
    }

    TSet<FIntPoint> DirtyCells;
    TMap<int32, FRTPSGrassRenderCell> InstanceUpdates;

    // 렌더링 파이프라인
    const auto FlushRendering = [&]()
        {
            GrassState.ConsumeDirtyCells( DirtyCells );

            FRTPSGrassRendering::CollectInstanceUpdates(
                *Component,
                GrassState,
                DirtyCells,
                InstanceUpdates
            );

            return FRTPSGrassRendering::ApplyInstances(
                *Component,
                InstanceUpdates
            );
        };

    // 월드 위치를 기준으로 그을림 검증
    const auto VerifyScorch = [&]( double X, float Expected )
        {
            for( int32 Index = 0; Index < Component->GetInstanceCount(); ++Index )
            {
                FTransform Transform;

                if( !Component->GetInstanceTransform( Index, Transform, true ) )
                {
                    continue;
                }

                if( FMath::IsNearlyEqual( Transform.GetLocation().X, X ) )
                {
                    return TestEqual(
                        TEXT( "Instance scorch amount" ),
                        Component->PerInstanceSMCustomData[Index * 3 + 2],
                        Expected
                    );
                }
            }

            AddError( TEXT( "Expected instance was not found" ) );
            return false;
        };

    // 1. 마른 잔디 점화
    TestTrue(
        TEXT( "Dry grass ignition" ),
        GrassFire.TryIgniteCell( DryCell )
    );

    TestTrue( TEXT( "Ignition rendering" ), FlushRendering() );

    TestEqual(
        TEXT( "All instances remain after ignition" ),
        Component->GetInstanceCount(),
        4
    );

    VerifyScorch( 25.0, 1.0f );
    VerifyScorch( 75.0, 1.0f );
    VerifyScorch( 150.0, 0.5f );
    VerifyScorch( 550.0, 0.0f );

    // 2. 2.75초 경과 - 일반 잔디로 화재 전파
    for( int32 Step = 0; Step < 11; ++Step )
    {
        GrassFire.Update( 0.25f, FVector2D::ZeroVector );
    }

    TestTrue(
        TEXT( "Normal grass is burning" ),
        GrassFire.IsBurning( NormalCell )
    );

    TestTrue( TEXT( "Propagation rendering" ), FlushRendering() );

    VerifyScorch( 150.0, 1.0f );
    VerifyScorch( 550.0, 0.0f );

    // 3. 누적 4초 경과 - 마른 잔디 소멸
    for( int32 Step = 0; Step < 5; ++Step )
    {
        GrassFire.Update( 0.25f, FVector2D::ZeroVector );
    }

    TestTrue( TEXT( "Consumption rendering" ), FlushRendering() );

    TestEqual(
        TEXT( "Only normal grass instances remain" ),
        Component->GetInstanceCount(),
        2
    );

    VerifyScorch( 150.0, 1.0f );
    VerifyScorch( 550.0, 0.0f );

    // 4. 누적 6.75초 경과 - 일반 잔디 연소 완료
    for( int32 Step = 0; Step < 11; ++Step )
    {
        GrassFire.Update( 0.25f, FVector2D::ZeroVector );
    }

    TestTrue( TEXT( "Burnout rendering" ), FlushRendering() );

    TestFalse(
        TEXT( "No active fires remain" ),
        GrassFire.HasBurningCells()
    );

    TestEqual(
        TEXT( "Burned normal grass remains" ),
        Component->GetInstanceCount(),
        2
    );

    VerifyScorch( 150.0, 1.0f );
    VerifyScorch( 550.0, 0.0f );

    // 5. 일반 잔디 상태 초기화
    GrassState.RemoveCell( NormalCell );

    TestTrue( TEXT( "Reset rendering" ), FlushRendering() );

    VerifyScorch( 150.0, 0.0f );
    VerifyScorch( 550.0, 0.0f );

    // 6. 추가 변경 사항 없음
    TestTrue( TEXT( "Empty rendering update" ), FlushRendering() );

    TestTrue( TEXT( "No remaining dirty cells" ), DirtyCells.IsEmpty() );
    TestTrue( TEXT( "No remaining instance updates" ), InstanceUpdates.IsEmpty() );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassRenderingFinalizedBatchTest,
    "RTPS.Grass.Rendering.FinalizedBatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassRenderingFinalizedBatchTest::RunTest( const FString& Parameters )
{
    FRTPSGrassStateCell State;
    State.ScorchAmount = 0.5f;
    TestFalse( TEXT( "Adjacent heat alone does not write the visual channel" ),
        FRTPSGrassRendering::ResolveFinalizedCell( &State ).IsSet() );
    State.FireState = ERTPSGrassFireState::Burning;
    TestFalse( TEXT( "A live flame does not change the finished scorch" ),
        FRTPSGrassRendering::ResolveFinalizedCell( &State ).IsSet() );
    State.FireState = ERTPSGrassFireState::Burned;
    const TOptional<FRTPSGrassRenderCell> Burned = FRTPSGrassRendering::ResolveFinalizedCell( &State );
    State.FireState = ERTPSGrassFireState::Consumed;
    const TOptional<FRTPSGrassRenderCell> Consumed = FRTPSGrassRendering::ResolveFinalizedCell( &State );
    if( !TestTrue( TEXT( "Both terminal states have an appearance" ), Burned.IsSet() && Consumed.IsSet() ) )
    {
        return false;
    }

    UWorld* World = UWorld::CreateWorld( EWorldType::Game, false );
    if( !TestNotNull( TEXT( "Test world" ), World ) )
    {
        return false;
    }
    ON_SCOPE_EXIT { World->DestroyWorld( false ); };
    URTPSGrassStumpSubsystem* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();
    if( !TestNotNull( TEXT( "World stump subsystem" ), Stumps ) )
    {
        return false;
    }

    for( const int32 OriginalStride : { 2, 4 } )
    {
        AActor* Owner = World->SpawnActor<AActor>();
        auto* Component = NewObject<UInstancedStaticMeshComponent>( Owner );
        Owner->SetRootComponent( Component );
        Owner->AddInstanceComponent( Component );
        Component->SetNumCustomDataFloats( OriginalStride );
        for( int32 Root = 0; Root < 3; ++Root )
        {
            const int32 Index = Component->AddInstance( FTransform( FVector( 100.0 * Root, 0.0, 0.0 ) ) );
            Component->SetCustomDataValue( Index, 0, Root + 10.0f, false );
            Component->SetCustomDataValue( Index, 1, Root + 20.0f, false );
            if( OriginalStride > 3 )
            {
                Component->SetCustomDataValue( Index, 3, Root + 30.0f, false );
            }
        }
        Component->RegisterComponent();
        Stumps->Track( Component, 2, 0.25f, World->GetTimeSeconds() );

        const TMap<int32, FRTPSGrassRenderCell> Updates = { { 0, Consumed.GetValue() }, { 2, Burned.GetValue() } };
        int32 RemovalCalls = 0;
        const bool bApplied = FRTPSGrassRendering::ApplyFinalizedInstances( *Component, Updates,
            [&]( TArray<int32>& Indices )
            {
                ++RemovalCalls;
                const int32 ExpectedCount = Component->GetInstanceCount() - Indices.Num();
                Stumps->RemoveGrassInstances( *Component, Indices );
                return Component->GetInstanceCount() == ExpectedCount;
            } );
        TestTrue( TEXT( "Mixed scorch and removal batch succeeds" ), bApplied );
        TestEqual( TEXT( "One delegated removal" ), RemovalCalls, 1 );
        TestEqual( TEXT( "Only the consumed root is removed" ), Component->GetInstanceCount(), 2 );
        if( !TestEqual( TEXT( "Custom data gains channel 2 without shrinking" ),
            Component->NumCustomDataFloats, FMath::Max( OriginalStride, 3 ) ) )
        {
            return false;
        }

        TSet<int32> RemainingRoots = { 1, 2 };
        for( int32 Index = 0; Index < Component->GetInstanceCount(); ++Index )
        {
            FTransform Transform;
            if( !TestTrue( TEXT( "Read surviving root" ), Component->GetInstanceTransform( Index, Transform ) ) )
            {
                return false;
            }
            const int32 Root = FMath::RoundToInt( Transform.GetLocation().X / 100.0 );
            TestEqual( TEXT( "Surviving root was expected" ), RemainingRoots.Remove( Root ), 1 );
            const int32 Offset = Index * Component->NumCustomDataFloats;
            TestEqual( TEXT( "Shape channel 0 follows its root" ), Component->PerInstanceSMCustomData[Offset], Root + 10.0f );
            TestEqual( TEXT( "Shape channel 1 follows its root" ), Component->PerInstanceSMCustomData[Offset + 1], Root + 20.0f );
            TestEqual( TEXT( "Scorch only belongs to the burned root" ),
                Component->PerInstanceSMCustomData[Offset + 2], Root == 2 ? 1.0f : 0.0f );
            if( OriginalStride > 3 )
            {
                TestEqual( TEXT( "Extra custom data follows its root" ), Component->PerInstanceSMCustomData[Offset + 3], Root + 30.0f );
            }
            TestEqual( TEXT( "Stump tracking follows the remapped root" ),
                Stumps->GetRemainingFraction( Component, Index ), Root == 2 ? 0.25f : 1.0f );
        }
        TestTrue( TEXT( "Both expected roots survived" ), RemainingRoots.IsEmpty() );
    }
    return true;
}

#endif
