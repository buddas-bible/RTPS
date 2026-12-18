#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassState.h"
#include "Grass/RTPSGrassFire.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireIgnitionTest,
    "RTPS.Grass.Fire.Ignition",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireIgnitionTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Center( 0, 0 );
    const FIntPoint Neighbor( 1, 0 );
    const FIntPoint Empty( 5, 5 );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Dry;

    GrassMap.SetCell( Center, MapCell );

    MapCell.Type = ERTPSGrassType::Normal;

    GrassMap.SetCell( Neighbor, MapCell );

    TestFalse(
        TEXT( "Empty cell cannot ignite" ),
        GrassFire.TryIgniteCell( Empty )
    );

    TestTrue(
        TEXT( "Dry grass can ignite" ),
        GrassFire.TryIgniteCell( Center )
    );

    TestFalse(
        TEXT( "Burning cell cannot ignite again" ),
        GrassFire.TryIgniteCell( Center )
    );

    TestTrue(
        TEXT( "Center is burning" ),
        GrassFire.IsBurning( Center )
    );

    TestFalse(
        TEXT( "Neighbor is not burning" ),
        GrassFire.IsBurning( Neighbor )
    );

    const FRTPSGrassStateCell* CenterState =
        GrassState.FindCell( Center );

    const FRTPSGrassStateCell* NeighborState =
        GrassState.FindCell( Neighbor );

    if( !TestNotNull( TEXT( "Center state" ), CenterState ) ||
        !TestNotNull( TEXT( "Neighbor state" ), NeighborState ) )
    {
        return false;
    }

    TestEqual(
        TEXT( "Center scorch amount" ),
        CenterState->ScorchAmount,
        1.0f
    );

    TestEqual(
        TEXT( "Neighbor scorch amount" ),
        NeighborState->ScorchAmount,
        0.5f
    );

    TestEqual(
        TEXT( "Neighbor burn progress" ),
        NeighborState->BurnProgress,
        0.0f
    );

    TestEqual(
        TEXT( "Burning cell count" ),
        GrassFire.GetBurningCells().Num(),
        1
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireCombustionTest,
    "RTPS.Grass.Fire.Combustion",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireCombustionTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Normal( 0, 0 );
    const FIntPoint Dry( 5, 5 );

    FRTPSGrassMapCell MapCell;

    MapCell.Type = ERTPSGrassType::Normal;
    GrassMap.SetCell( Normal, MapCell );

    MapCell.Type = ERTPSGrassType::Dry;
    GrassMap.SetCell( Dry, MapCell );

    TestTrue(
        TEXT( "Normal grass ignition" ),
        GrassFire.TryIgniteCell( Normal )
    );

    TestTrue(
        TEXT( "Dry grass ignition" ),
        GrassFire.TryIgniteCell( Dry )
    );

    // 2초 경과
    GrassFire.Update( 2.0f, FVector2D::ZeroVector );

    const FRTPSGrassStateCell* NormalState =
        GrassState.FindCell( Normal );

    const FRTPSGrassStateCell* DryState =
        GrassState.FindCell( Dry );

    if( !TestNotNull( TEXT( "Normal grass state" ), NormalState ) ||
        !TestNotNull( TEXT( "Dry grass state" ), DryState ) )
    {
        return false;
    }

    TestEqual(
        TEXT( "Normal grass burn progress" ),
        NormalState->BurnProgress,
        0.5f
    );

    TestEqual(
        TEXT( "Dry grass burn progress" ),
        DryState->BurnProgress,
        0.5f
    );

    TestTrue(
        TEXT( "Normal grass is still burning" ),
        GrassFire.IsBurning( Normal )
    );

    TestTrue(
        TEXT( "Dry grass is still burning" ),
        GrassFire.IsBurning( Dry )
    );

    // 추가 2초 경과
    GrassFire.Update( 2.0f, FVector2D::ZeroVector );

    NormalState = GrassState.FindCell( Normal );
    DryState = GrassState.FindCell( Dry );

    if( !TestNotNull( TEXT( "Final normal grass state" ), NormalState ) ||
        !TestNotNull( TEXT( "Final dry grass state" ), DryState ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Normal grass is burned" ),
        NormalState->FireState == ERTPSGrassFireState::Burned
    );

    TestTrue(
        TEXT( "Dry grass is consumed" ),
        DryState->FireState == ERTPSGrassFireState::Consumed
    );

    TestEqual(
        TEXT( "Normal grass final burn progress" ),
        NormalState->BurnProgress,
        1.0f
    );

    TestEqual(
        TEXT( "Dry grass final burn progress" ),
        DryState->BurnProgress,
        1.0f
    );

    TestEqual(
        TEXT( "Normal grass remains scorched" ),
        NormalState->ScorchAmount,
        1.0f
    );

    TestFalse(
        TEXT( "No remaining burning cells" ),
        GrassFire.HasBurningCells()
    );

    TestFalse(
        TEXT( "Burned grass cannot ignite again" ),
        GrassFire.TryIgniteCell( Normal )
    );

    TestFalse(
        TEXT( "Consumed grass cannot ignite again" ),
        GrassFire.TryIgniteCell( Dry )
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFirePropagationTest,
    "RTPS.Grass.Fire.Propagation",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFirePropagationTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Center( 0, 0 );
    const FIntPoint Downwind( 1, 0 );
    const FIntPoint Upwind( -1, 0 );
    const FIntPoint North( 0, 1 );
    const FIntPoint South( 0, -1 );

    FRTPSGrassMapCell MapCell;

    MapCell.Type = ERTPSGrassType::Dry;
    GrassMap.SetCell( Center, MapCell );

    MapCell.Type = ERTPSGrassType::Normal;
    GrassMap.SetCell( Downwind, MapCell );
    GrassMap.SetCell( Upwind, MapCell );
    GrassMap.SetCell( North, MapCell );
    GrassMap.SetCell( South, MapCell );

    const FVector2D Wind( 1.0, 0.0 );

    TestTrue(
        TEXT( "Center ignition" ),
        GrassFire.TryIgniteCell( Center )
    );

    for( int32 Step = 0; Step < 8; ++Step )
    {
        GrassFire.Update( 0.25f, Wind );
    }
    TestFalse( TEXT( "Downwind waits until 2.25 s" ), GrassFire.IsBurning( Downwind ) );
    GrassFire.Update( 0.25f, Wind );
    TestTrue( TEXT( "Downwind ignites at 2.25 s" ), GrassFire.IsBurning( Downwind ) );
    TestFalse( TEXT( "North waits for the calm delay" ), GrassFire.IsBurning( North ) );
    TestFalse( TEXT( "South waits for the calm delay" ), GrassFire.IsBurning( South ) );

    GrassFire.Update( 0.25f, Wind );
    GrassFire.Update( 0.25f, Wind );
    TestTrue( TEXT( "North ignites at 2.75 s" ), GrassFire.IsBurning( North ) );
    TestTrue( TEXT( "South ignites at 2.75 s" ), GrassFire.IsBurning( South ) );
    TestFalse( TEXT( "Upwind waits until 3.25 s" ), GrassFire.IsBurning( Upwind ) );

    GrassFire.Update( 0.25f, Wind );
    GrassFire.Update( 0.25f, Wind );
    TestTrue( TEXT( "Upwind ignites at 3.25 s" ), GrassFire.IsBurning( Upwind ) );

    for( int32 Step = 0; Step < 3; ++Step )
    {
        GrassFire.Update( 0.25f, Wind );
    }
    TestFalse( TEXT( "Center has finished burning at 4 s" ), GrassFire.IsBurning( Center ) );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireExtinguishTest,
    "RTPS.Grass.Fire.Extinguish",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireExtinguishTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Center( 0, 0 );
    const FIntPoint Neighbor( 1, 0 );

    FRTPSGrassMapCell MapCell;

    MapCell.Type = ERTPSGrassType::Dry;
    GrassMap.SetCell( Center, MapCell );

    MapCell.Type = ERTPSGrassType::Normal;
    GrassMap.SetCell( Neighbor, MapCell );

    TestTrue(
        TEXT( "Center ignition" ),
        GrassFire.TryIgniteCell( Center )
    );

    // 2초 동안 연소
    GrassFire.Update( 2.0f, FVector2D::ZeroVector );

    TestTrue(
        TEXT( "Center extinguished" ),
        GrassFire.TryExtinguishCell( Center )
    );

    TestFalse(
        TEXT( "Cannot extinguish twice" ),
        GrassFire.TryExtinguishCell( Center )
    );

    TestFalse(
        TEXT( "No active fire after extinguishing" ),
        GrassFire.HasBurningCells()
    );

    // 소화 이후 4초 경과
    GrassFire.Update( 4.0f, FVector2D::ZeroVector );

    const FRTPSGrassStateCell* State =
        GrassState.FindCell( Center );

    if( !TestNotNull( TEXT( "Extinguished state" ), State ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Fire state is extinguished" ),
        State->FireState == ERTPSGrassFireState::Extinguished
    );

    TestEqual(
        TEXT( "Burn progress is preserved" ),
        State->BurnProgress,
        0.5f
    );

    TestEqual(
        TEXT( "Scorch amount is preserved" ),
        State->ScorchAmount,
        1.0f
    );

    TestFalse(
        TEXT( "Extinguished fire cannot spread" ),
        GrassFire.IsBurning( Neighbor )
    );

    // 재점화
    TestTrue(
        TEXT( "Extinguished grass can reignite" ),
        GrassFire.TryIgniteCell( Center )
    );

    State = GrassState.FindCell( Center );

    if( !TestNotNull( TEXT( "Reignited state" ), State ) )
    {
        return false;
    }

    TestEqual(
        TEXT( "Reignition preserves burn progress" ),
        State->BurnProgress,
        0.5f
    );

    GrassFire.Update( 0.75f, FVector2D::ZeroVector );
    TestFalse( TEXT( "Reignition restarts the spread delay" ), GrassFire.IsBurning( Neighbor ) );
    GrassFire.Update( 2.0f, FVector2D::ZeroVector );

    TestTrue(
        TEXT( "Reignited fire can spread" ),
        GrassFire.IsBurning( Neighbor )
    );

    TestEqual(
        TEXT( "Two active burning cells" ),
        GrassFire.GetBurningCells().Num(),
        2
    );

    // 전체 소화
    GrassFire.ExtinguishAll();

    TestFalse(
        TEXT( "All fires extinguished" ),
        GrassFire.HasBurningCells()
    );

    const FRTPSGrassStateCell* CenterState =
        GrassState.FindCell( Center );

    const FRTPSGrassStateCell* NeighborState =
        GrassState.FindCell( Neighbor );

    if( !TestNotNull( TEXT( "Final center state" ), CenterState ) ||
        !TestNotNull( TEXT( "Final neighbor state" ), NeighborState ) )
    {
        return false;
    }

    TestTrue(
        TEXT( "Center is extinguished" ),
        CenterState->FireState == ERTPSGrassFireState::Extinguished
    );

    TestTrue(
        TEXT( "Neighbor is extinguished" ),
        NeighborState->FireState == ERTPSGrassFireState::Extinguished
    );

    TestEqual(
        TEXT( "Final center burn progress" ),
        CenterState->BurnProgress,
        0.84375f
    );

    TestEqual(
        TEXT( "Final neighbor burn progress" ),
        NeighborState->BurnProgress,
        0.0f
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireSphereTest,
    "RTPS.Grass.Fire.IgniteSphere",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireSphereTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap GrassMap;
    FRTPSGrassState GrassState;
    FRTPSGrassFire GrassFire( GrassMap, GrassState );

    const FIntPoint Center( 0, 0 );
    const FIntPoint Boundary( 1, 0 );
    const FIntPoint Diagonal( 1, 1 );
    const FIntPoint Outside( 2, 0 );
    const FIntPoint Elevated( -1, 0 );
    const FIntPoint Empty( 0, -1 );

    FRTPSGrassMapCell MapCell;
    MapCell.Type = ERTPSGrassType::Normal;
    MapCell.GroundZ = 0.0;

    GrassMap.SetCell( Center, MapCell );
    GrassMap.SetCell( Boundary, MapCell );
    GrassMap.SetCell( Diagonal, MapCell );
    GrassMap.SetCell( Outside, MapCell );

    MapCell.GroundZ = 100.0;

    GrassMap.SetCell( Elevated, MapCell );

    const FVector Origin( 50.0, 50.0, 0.0 );

    TestEqual(
        TEXT( "Zero radius cannot ignite" ),
        GrassFire.IgniteSphere( Origin, 0.0 ),
        0
    );

    TestEqual(
        TEXT( "Negative radius cannot ignite" ),
        GrassFire.IgniteSphere( Origin, -100.0 ),
        0
    );

    TestFalse(
        TEXT( "No burning cells before valid ignition" ),
        GrassFire.HasBurningCells()
    );

    TestEqual(
        TEXT( "Two cells ignite inside sphere" ),
        GrassFire.IgniteSphere( Origin, 100.0 ),
        2
    );

    TestTrue(
        TEXT( "Center is burning" ),
        GrassFire.IsBurning( Center )
    );

    TestTrue(
        TEXT( "Boundary cell is burning" ),
        GrassFire.IsBurning( Boundary )
    );

    TestFalse(
        TEXT( "Diagonal cell is outside sphere" ),
        GrassFire.IsBurning( Diagonal )
    );

    TestFalse(
        TEXT( "Outside cell is not burning" ),
        GrassFire.IsBurning( Outside )
    );

    TestFalse(
        TEXT( "Elevated cell is outside sphere" ),
        GrassFire.IsBurning( Elevated )
    );

    TestFalse(
        TEXT( "Empty cell cannot ignite" ),
        GrassFire.IsBurning( Empty )
    );

    TestEqual(
        TEXT( "Repeated sphere ignition adds no cells" ),
        GrassFire.IgniteSphere( Origin, 100.0 ),
        0
    );

    TestEqual(
        TEXT( "Final burning cell count" ),
        GrassFire.GetBurningCells().Num(),
        2
    );

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassFireRuntimeTimingTest,
    "RTPS.Grass.Fire.RuntimeTiming",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassFireRuntimeTimingTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap Map;
    FRTPSGrassState State;
    FRTPSGrassFire Fire( Map, State );
    const FIntPoint Parent( 0, 0 );
    const FIntPoint Child( 1, 0 );
    const FIntPoint Grandchild( 2, 0 );
    Map.SetCell( Parent, { ERTPSGrassType::Dry } );
    Map.SetCell( Child, { ERTPSGrassType::Dry } );
    Map.SetCell( Grandchild, { ERTPSGrassType::Dry } );

    const auto UpdateAt = [&]( double Now )
    {
        Fire.UpdateTo( Now, FVector2D::ZeroVector, []( const FIntPoint& ) {},
            []( const FIntPoint&, const FRTPSGrassStateCell&, float ) {} );
    };
    TestTrue( TEXT( "Parent ignites" ), Fire.TryIgniteCell( Parent, 10.0, FVector2D::ZeroVector ) );
    TestTrue( TEXT( "Child ignites mid-tick" ), Fire.TryIgniteCell( Child, 10.125, FVector2D::ZeroVector, Parent ) );
    UpdateAt( 10.25 );
    TestEqual( TEXT( "Only time since child ignition is charged" ), Fire.GetBurnProgress( Child ), 0.03125f );
    UpdateAt( 13.0 );
    TestFalse( TEXT( "Child cannot spread while its parent is burning" ), Fire.IsBurning( Grandchild ) );
    UpdateAt( 14.0 );
    TestFalse( TEXT( "Parent finishes before the next hop" ), Fire.IsBurning( Parent ) );
    UpdateAt( 14.0625 );
    TestTrue( TEXT( "The next hop begins after the parent finishes" ), Fire.IsBurning( Grandchild ) );

    const FIntPoint DelayedSource( 10, 0 );
    const FIntPoint DelayedTarget( 11, 0 );
    Map.SetCell( DelayedSource, { ERTPSGrassType::Dry } );
    Map.SetCell( DelayedTarget, { ERTPSGrassType::Normal } );
    TestTrue( TEXT( "Delayed source ignites" ), Fire.TryIgniteCell( DelayedSource, 14.0625, FVector2D::ZeroVector ) );
    UpdateAt( 18.0625 );
    TestFalse( TEXT( "Delayed source has finished burning" ), Fire.IsBurning( DelayedSource ) );
    TestFalse( TEXT( "A source completing on its first update cannot spread" ), Fire.IsBurning( DelayedTarget ) );

    const FIntPoint Regenerating( 20, 0 );
    Map.SetCell( Regenerating, { ERTPSGrassType::Dry } );
    TestTrue( TEXT( "Regenerating cell ignites" ), Fire.TryIgniteCell( Regenerating, 18.0625, FVector2D::ZeroVector ) );
    UpdateAt( 19.0625 );
    Map.RemoveCell( Regenerating );
    UpdateAt( 20.0625 );
    TestTrue( TEXT( "Unknown distribution preserves the active fire" ), Fire.IsBurning( Regenerating ) );
    TestEqual( TEXT( "Unknown distribution consumes no fuel" ), Fire.GetBurnProgress( Regenerating ), 0.25f );
    Map.SetCell( Regenerating, { ERTPSGrassType::Normal, 0.0, FRTPSGrassFire::MinimumFuel } );
    UpdateAt( 20.3125 );
    const FRTPSGrassStateCell* Result = State.FindCell( Regenerating );
    TestTrue( TEXT( "Low fuel ends the fire using its ignition type" ),
        Result && Result->FireState == ERTPSGrassFireState::Consumed );
    return true;
}

#endif
