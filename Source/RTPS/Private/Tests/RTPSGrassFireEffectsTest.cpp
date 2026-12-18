#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassState.h"
#include "Grass/RTPSGrassFire.h"
#include "Grass/RTPSGrassFireEffects.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectsCollectCandidatesTest,
    "RTPS.Grass.FireEffects.CollectCandidates",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectsCollectCandidatesTest::RunTest(
    const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Center( 0, 0 );
    const FIntPoint West( -1, 0 );
    const FIntPoint South( 0, -1 );
    const FIntPoint Elevated( 1, 0 );
    const FIntPoint Outside( 2, 0 );
    const FIntPoint Unburned( 0, 1 );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Normal;
    MapCell.GroundZ = 0.0;

    GrassMap.SetCell( Center, MapCell );
    GrassMap.SetCell( West, MapCell );
    GrassMap.SetCell( South, MapCell );
    GrassMap.SetCell( Outside, MapCell );
    GrassMap.SetCell( Unburned, MapCell );

    MapCell.GroundZ = 100.0;

    GrassMap.SetCell( Elevated, MapCell );

    // 의도적으로 거리순과 다른 순서로 점화
    TestTrue( TEXT( "Outside ignition" ), GrassFire.TryIgniteCell( Outside ) );
    TestTrue( TEXT( "South ignition" ), GrassFire.TryIgniteCell( South ) );
    TestTrue( TEXT( "Elevated ignition" ), GrassFire.TryIgniteCell( Elevated ) );
    TestTrue( TEXT( "West ignition" ), GrassFire.TryIgniteCell( West ) );
    TestTrue( TEXT( "Center ignition" ), GrassFire.TryIgniteCell( Center ) );

    const FVector ViewerLocation( 50.0, 50.0, 0.0 );

    TArray<FRTPSGrassFireEffectCell> Candidates;

    // 이전 수집 결과가 남아 있는 상황
    Candidates.Add( FRTPSGrassFireEffectCell{} );

    // 100cm 범위 수집
    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        100.0,
        Candidates
    );

    if( !TestEqual( TEXT( "Four candidates within horizontal range" ),
        Candidates.Num(), 4 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Center is first" ),
        Candidates[0].Coordinates == Center
    );

    TestTrue(
        TEXT( "West precedes south at equal distance" ),
        Candidates[1].Coordinates == West
    );

    TestTrue(
        TEXT( "South is third" ),
        Candidates[2].Coordinates == South
    );

    TestTrue(
        TEXT( "Center world location" ),
        Candidates[0].Location.Equals( FVector( 50.0, 50.0, 0.0 ) )
    );

    TestTrue(
        TEXT( "West world location" ),
        Candidates[1].Location.Equals( FVector( -50.0, 50.0, 0.0 ) )
    );

    TestTrue(
        TEXT( "South world location" ),
        Candidates[2].Location.Equals( FVector( 50.0, -50.0, 0.0 ) )
    );

    // 표현 범위를 150cm로 확대
    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        150.0,
        Candidates
    );

    if( !TestEqual( TEXT( "Four candidates within expanded range" ),
        Candidates.Num(), 4 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Elevated cell is fourth" ),
        Candidates[3].Coordinates == Elevated
    );

    TestTrue(
        TEXT( "Elevated cell preserves ground height" ),
        Candidates[3].Location.Equals(
            FVector( 150.0, 50.0, 100.0 ) )
    );

    // 중앙 격자 소화
    TestTrue(
        TEXT( "Center extinguished" ),
        GrassFire.TryExtinguishCell( Center )
    );

    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        100.0,
        Candidates
    );

    if( !TestEqual( TEXT( "Three candidates after extinguishing" ),
        Candidates.Num(), 3 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "West is now first" ),
        Candidates[0].Coordinates == West
    );

    TestTrue(
        TEXT( "South is now second" ),
        Candidates[1].Coordinates == South
    );

    // 잘못된 표현 거리
    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        0.0,
        Candidates
    );

    TestTrue(
        TEXT( "Zero distance clears candidates" ),
        Candidates.IsEmpty()
    );

    // 효과 수집은 실제 연소 상태에 영향을 주지 않아야 함
    TestEqual(
        TEXT( "Remaining burning cell count" ),
        GrassFire.GetBurningCells().Num(),
        4
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectsSelectNearEffectsTest,
    "RTPS.Grass.FireEffects.SelectNearEffects",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectsSelectNearEffectsTest::RunTest(
    const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FVector ViewerLocation( 50.0, 50.0, 0.0 );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Normal;
    MapCell.GroundZ = 0.0;

    TArray<FRTPSGrassFireEffectCell> Candidates;
    TArray<FRTPSGrassFireEffectCell> NearEffects;

    // 1. 근거리 표현 범위 검증
    const FIntPoint Inside( 34, 0 );
    const FIntPoint Boundary( 35, 0 );
    const FIntPoint Outside( 36, 0 );

    GrassMap.SetCell( Inside, MapCell );
    GrassMap.SetCell( Boundary, MapCell );
    GrassMap.SetCell( Outside, MapCell );

    GrassFire.TryIgniteCell( Outside );
    GrassFire.TryIgniteCell( Boundary );
    GrassFire.TryIgniteCell( Inside );

    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        12000.0,
        Candidates
    );

    TestEqual(
        TEXT( "Three collected candidates" ),
        Candidates.Num(),
        3
    );

    FRTPSGrassFireEffects::SelectNearEffects(
        Candidates,
        ViewerLocation,
        NearEffects
    );

    if( !TestEqual( TEXT( "Two near effects" ),
        NearEffects.Num(), 2 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Inside cell is selected" ),
        NearEffects[0].Coordinates == Inside
    );

    TestTrue(
        TEXT( "Boundary cell is selected" ),
        NearEffects[1].Coordinates == Boundary
    );

    // 2. 최대 근거리 효과 개수 검증
    for( int32 X = 0; X < 30; ++X )
    {
        const FIntPoint Coordinates( X, 0 );

        GrassMap.SetCell( Coordinates, MapCell );
        GrassFire.TryIgniteCell( Coordinates );
    }

    FRTPSGrassFireEffects::CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        12000.0,
        Candidates
    );

    TestEqual(
        TEXT( "Thirty-three collected candidates" ),
        Candidates.Num(),
        33
    );

    FRTPSGrassFireEffects::SelectNearEffects(
        Candidates,
        ViewerLocation,
        NearEffects
    );

    if( !TestEqual( TEXT( "Near effects are limited to 24" ),
        NearEffects.Num(), 24 ) )
    {
        return false;
    }

    // 가까운 24개 격자가 순서대로 선정되었는지 확인
    for( int32 Index = 0; Index < NearEffects.Num(); ++Index )
    {
        TestTrue(
            TEXT( "Nearest cell is selected in order" ),
            NearEffects[Index].Coordinates == FIntPoint( Index, 0 )
        );
    }

    // 3. 빈 후보 배열 처리
    Candidates.Reset();

    FRTPSGrassFireEffects::SelectNearEffects(
        Candidates,
        ViewerLocation,
        NearEffects
    );

    TestTrue(
        TEXT( "Empty candidates clear near effects" ),
        NearEffects.IsEmpty()
    );

    // 4. 실제 연소 상태에 영향을 주지 않는지 확인
    TestEqual(
        TEXT( "All burning cells are preserved" ),
        GrassFire.GetBurningCells().Num(),
        33
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectsSelectFarEffectsTest,
    "RTPS.Grass.FireEffects.SelectFarEffects",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectsSelectFarEffectsTest::RunTest(
    const FString& Parameters )
{
    const FVector ViewerLocation( 50.0, 50.0, 0.0 );

    TArray<FRTPSGrassFireEffectCell> Candidates;
    TArray<FRTPSGrassFireEffectCell> NearEffects;
    TArray<FRTPSGrassFireEffectGroup> FarEffects;

    const auto AddCandidate = [&]( int32 X, int32 Y, double Z = 0.0 )
        {
            FRTPSGrassFireEffectCell Cell;

            Cell.Coordinates = FIntPoint( X, Y );
            Cell.Location = FVector(
                X * 100.0 + 50.0,
                Y * 100.0 + 50.0,
                Z
            );

            Candidates.Add( Cell );
        };

    // 1. 그룹화 및 평균 위치 검증
    AddCandidate( 35, 0 );
    AddCandidate( 40, 0 );
    AddCandidate( 41, 0 );
    AddCandidate( 43, 0 );
    AddCandidate( 47, 0 );
    AddCandidate( 48, 0 );
    AddCandidate( -42, 0 );
    AddCandidate( -41, 0 );
    AddCandidate( 120, 0 );
    AddCandidate( 121, 0 );
    AddCandidate( 0, 120, 100.0 );

    FarEffects.Add( FRTPSGrassFireEffectGroup{} );
    FRTPSGrassFireEffects::SelectFarEffects( Candidates, ViewerLocation, FarEffects );
    if( !TestEqual( TEXT( "Seven connected far groups in range" ), FarEffects.Num(), 7 ) )
    {
        return false;
    }

    const FIntPoint ExpectedCoordinates[] = {
        {40, 0}, {-42, 0}, {43, 0}, {47, 0}, {48, 0}, {0, 120}, {120, 0}
    };
    const FVector ExpectedLocations[] = {
        {4100.0, 50.0, 0.0}, {-4100.0, 50.0, 0.0}, {4350.0, 50.0, 0.0},
        {4750.0, 50.0, 0.0}, {4850.0, 50.0, 0.0}, {50.0, 12050.0, 100.0}, {12050.0, 50.0, 0.0}
    };
    const int32 ExpectedCounts[] = {2, 2, 1, 1, 1, 1, 1};

    for( int32 Index = 0; Index < FarEffects.Num(); ++Index )
    {
        const FRTPSGrassFireEffectGroup& Effect = FarEffects[Index];
        TestEqual( TEXT( "Cluster key is its first cell in coordinate order" ), Effect.Coordinates, ExpectedCoordinates[Index] );
        TestTrue( TEXT( "Cluster is centered at the mean position" ), Effect.Location.Equals( ExpectedLocations[Index] ) );
        TestEqual( TEXT( "Cluster contains its cardinally connected cells inside the tile" ),
            Effect.BurningCellCount, ExpectedCounts[Index] );
    }

    Candidates.Reset();
    for( int32 X = 0; X < 26; ++X )
    {
        AddCandidate( X, 0 );
    }
    for( int32 Index = 0; Index < 10; ++Index )
    {
        AddCandidate( 40 + Index * 8, 0 );
    }

    FRTPSGrassFireEffects::SelectNearEffects( Candidates, ViewerLocation, NearEffects );
    TestEqual( TEXT( "Near effects are limited to 24" ), NearEffects.Num(), 24 );
    FRTPSGrassFireEffects::SelectFarEffects( Candidates, ViewerLocation, FarEffects );
    if( !TestEqual( TEXT( "Far effects are limited to 8" ), FarEffects.Num(), 8 ) )
    {
        return false;
    }

    for( int32 Index = 0; Index < FarEffects.Num(); ++Index )
    {
        TestEqual( TEXT( "Near overflow is excluded and the nearest far groups are selected" ),
            FarEffects[Index].Coordinates, FIntPoint( 40 + Index * 8, 0 ) );
        TestEqual( TEXT( "Far group contains one cell" ), FarEffects[Index].BurningCellCount, 1 );
    }

    // 3. 빈 후보 배열 처리
    Candidates.Reset();

    FRTPSGrassFireEffects::SelectFarEffects( Candidates, ViewerLocation, FarEffects );

    TestTrue(
        TEXT( "Empty candidates clear far effects" ),
        FarEffects.IsEmpty()
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectsSelectEffectsTest,
    "RTPS.Grass.FireEffects.SelectEffects",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectsSelectEffectsTest::RunTest(
    const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Normal;
    MapCell.GroundZ = 0.0;

    const auto AddBurningCell = [&]( int32 X, int32 Y )
        {
            const FIntPoint Coordinates( X, Y );

            GrassMap.SetCell( Coordinates, MapCell );

            TestTrue(
                TEXT( "Cell ignition succeeds" ),
                GrassFire.TryIgniteCell( Coordinates )
            );
        };

    // 근거리 연소 격자 26개
    for( int32 X = 0; X < 26; ++X )
    {
        AddBurningCell( X, 0 );
    }

    // 서로 다른 원거리 그룹 10개
    for( int32 Index = 0; Index < 10; ++Index )
    {
        AddBurningCell( 40 + Index * 8, 0 );
    }

    // 최대 표현 범위 밖의 연소 격자
    AddBurningCell( 121, 0 );

    // 점화되지 않은 격자
    GrassMap.SetCell( FIntPoint( 27, 0 ), MapCell );

    const FVector ViewerLocation( 50.0, 50.0, 0.0 );

    FRTPSGrassFireEffectSelection Selection;

    // 1. 통합 효과 선정
    FRTPSGrassFireEffects::SelectEffects(
        GrassMap,
        GrassFire,
        ViewerLocation,
        Selection
    );

    if( !TestEqual( TEXT( "Near effect count" ),
        Selection.NearEffects.Num(), 24 ) ||
        !TestEqual( TEXT( "Far effect count" ),
            Selection.FarEffects.Num(), 8 ) )
    {
        return false;
    }

    // 근거리 효과 선정 순서 검증
    for( int32 Index = 0; Index < 24; ++Index )
    {
        TestTrue(
            TEXT( "Correct near effect coordinates" ),
            Selection.NearEffects[Index].Coordinates ==
                FIntPoint( Index, 0 )
        );
    }

    for( int32 Index = 0; Index < 8; ++Index )
    {
        TestEqual( TEXT( "Far group key represents its first connected cell" ),
            Selection.FarEffects[Index].Coordinates, FIntPoint( 40 + Index * 8, 0 ) );
    }

    TestEqual(
        TEXT( "Effect selection preserves burning cells" ),
        GrassFire.GetBurningCells().Num(),
        37
    );

    // 2. 가장 가까운 격자 소화
    TestTrue(
        TEXT( "Nearest cell extinguished" ),
        GrassFire.TryExtinguishCell( FIntPoint( 0, 0 ) )
    );

    FRTPSGrassFireEffects::SelectEffects(
        GrassMap,
        GrassFire,
        ViewerLocation,
        Selection
    );

    if( !TestEqual( TEXT( "Near effects remain limited" ),
        Selection.NearEffects.Num(), 24 ) ||
        !TestEqual( TEXT( "Far effects remain limited" ),
            Selection.FarEffects.Num(), 8 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Next nearest cell is selected first" ),
        Selection.NearEffects[0].Coordinates == FIntPoint( 1, 0 )
    );

    TestTrue(
        TEXT( "Previous overflow cell becomes near effect" ),
        Selection.NearEffects.Last().Coordinates == FIntPoint( 24, 0 )
    );

    TestEqual(
        TEXT( "Unchanged far grouping after a near fire ends" ),
        Selection.FarEffects[0].Coordinates,
        FIntPoint( 40, 0 )
    );

    // 3. 플레이어 위치 이동
    const FVector NewViewerLocation( 12150.0, 50.0, 0.0 );

    FRTPSGrassFireEffects::SelectEffects(
        GrassMap,
        GrassFire,
        NewViewerLocation,
        Selection
    );

    if( !TestEqual( TEXT( "Five near effects after movement" ),
        Selection.NearEffects.Num(), 5 ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Previously distant cell is now nearest" ),
        Selection.NearEffects[0].Coordinates == FIntPoint( 121, 0 )
    );

    // 4. 전체 소화
    GrassFire.ExtinguishAll();

    FRTPSGrassFireEffects::SelectEffects(
        GrassMap,
        GrassFire,
        NewViewerLocation,
        Selection
    );

    TestTrue(
        TEXT( "Near effects are cleared" ),
        Selection.NearEffects.IsEmpty()
    );

    TestTrue(
        TEXT( "Far effects are cleared" ),
        Selection.FarEffects.IsEmpty()
    );

    TestFalse(
        TEXT( "No active fires remain" ),
        GrassFire.HasBurningCells()
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireEffectsBurnProgressTest,
    "RTPS.Grass.FireEffects.BurnProgress",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireEffectsBurnProgressTest::RunTest(
    const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Coordinates( 0, 0 );
    const FVector ViewerLocation( 50.0, 50.0, 0.0 );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Normal;
    MapCell.GroundZ = 0.0;

    GrassMap.SetCell( Coordinates, MapCell );

    if( !TestTrue(
        TEXT( "Cell ignition succeeds" ),
        GrassFire.TryIgniteCell( Coordinates ) ) )
    {
        return false;
    }

    FRTPSGrassFireEffectSelection Selection;

    const auto TestBurnProgress = [&]( float ExpectedProgress )
        {
            FRTPSGrassFireEffects::SelectEffects(
                GrassMap,
                GrassFire,
                ViewerLocation,
                Selection
            );

            if( !TestEqual(
                TEXT( "One near effect selected" ),
                Selection.NearEffects.Num(), 1 ) )
            {
                return;
            }

            TestTrue(
                TEXT( "Burn progress matches expected value" ),
                FMath::IsNearlyEqual(
                    Selection.NearEffects[0].BurnProgress,
                    ExpectedProgress
                )
            );
        };

    // 1. 점화 직후
    TestBurnProgress( 0.0f );

    // 2. 연소 1초 경과
    GrassFire.Update( 1.0f, FVector2D::ZeroVector );
    TestBurnProgress( 0.25f );

    // 3. 연소 2초 경과
    GrassFire.Update( 1.0f, FVector2D::ZeroVector );
    TestBurnProgress( 0.5f );

    // 4. 연소 3초 경과
    GrassFire.Update( 1.0f, FVector2D::ZeroVector );
    TestBurnProgress( 0.75f );

    // 5. 연소 완료
    GrassFire.Update( 1.0f, FVector2D::ZeroVector );

    FRTPSGrassFireEffects::SelectEffects(
        GrassMap,
        GrassFire,
        ViewerLocation,
        Selection
    );

    TestTrue(
        TEXT( "Completed fire has no near effect" ),
        Selection.NearEffects.IsEmpty()
    );

    TestTrue(
        TEXT( "Completed fire has no far effect" ),
        Selection.FarEffects.IsEmpty()
    );

    TestTrue(
        TEXT( "Completed burn progress is preserved" ),
        FMath::IsNearlyEqual(
            GrassFire.GetBurnProgress( Coordinates ),
            1.0f
        )
    );

    return true;
}

#endif