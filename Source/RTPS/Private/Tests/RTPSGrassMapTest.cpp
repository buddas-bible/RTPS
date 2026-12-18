#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassLandscapeData.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassMapCellRegistrationTest,
    "RTPS.Grass.Map.CellRegistration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassMapCellRegistrationTest::RunTest( const FString& Parameters )
{
    FRTPSGrassMap Map;
    const FIntPoint Burnable( -2, -2 );
    const FIntPoint Empty( -1, -2 );

    Map.SetCell( Burnable, { ERTPSGrassType::Dry, 42.0 } );
    TestNull( TEXT( "Unregistered cell in an allocated chunk" ), Map.FindCell( Empty ) );

    Map.SetCell( Empty, { ERTPSGrassType::None, 13.0 } );
    const FRTPSGrassMapCell* EmptyCell = Map.FindCell( Empty );
    if( TestNotNull( TEXT( "Registered empty cell" ), EmptyCell ) )
    {
        TestTrue( TEXT( "Registered cell type is None" ), EmptyCell->Type == ERTPSGrassType::None );
        TestEqual( TEXT( "Registered ground height" ), EmptyCell->GroundZ, 13.0 );
    }

    Map.RemoveCell( Empty );
    TestNull( TEXT( "Removing a single cell clears registration" ), Map.FindCell( Empty ) );
    TestNotNull( TEXT( "Removing a single cell leaves adjacent registrations intact" ), Map.FindCell( Burnable ) );
    Map.RemoveChunk( FRTPSGrassGrid::CellToChunk( Burnable ) );
    TestNull( TEXT( "Chunk removal clears registration" ), Map.FindCell( Burnable ) );
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassMapNeighborhoodTest,
    "RTPS.Grass.Map.NeighborhoodPopulation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassMapNeighborhoodTest::RunTest( const FString& Parameters )
{
    URTPSVegetationGridSubsystem::FPCGGrassCell FirstOrder;
    FirstOrder.Add( ERTPSGrassType::Dry, 12.0, 2 );
    FirstOrder.Add( ERTPSGrassType::Normal, 34.0, 3 );
    FirstOrder.Add( ERTPSGrassType::Normal, 31.0, 1 );
    URTPSVegetationGridSubsystem::FPCGGrassCell ReverseOrder;
    ReverseOrder.Add( ERTPSGrassType::Normal, 31.0, 1 );
    ReverseOrder.Add( ERTPSGrassType::Normal, 34.0, 3 );
    ReverseOrder.Add( ERTPSGrassType::Dry, 12.0, 2 );
    TestTrue( TEXT( "PCG cell type is independent of registration order" ),
        FirstOrder.Type == ERTPSGrassType::Normal && ReverseOrder.Type == FirstOrder.Type );
    TestEqual( TEXT( "PCG root height is the lowest height of the winning type" ), FirstOrder.GroundZ, 31.0 );
    TestEqual( TEXT( "PCG root height is independent of registration order" ), ReverseOrder.GroundZ, FirstOrder.GroundZ );
    TestEqual( TEXT( "PCG cell counts roots of all contributing types" ), FirstOrder.RootCount, 6 );
    ReverseOrder.Add( ERTPSGrassType::None, 44.0, 1 );
    TestTrue( TEXT( "An explicit no-grass mask takes priority over grass types" ), ReverseOrder.Type == ERTPSGrassType::None );

    FRTPSGrassLayerWeights Weights;
    Weights.Normal = 0.5f;
    Weights.Dry = 0.5f;
    TestTrue( TEXT( "Equal weights at the threshold select normal grass" ),
        URTPSVegetationGridSubsystem::ResolveLandscapeGrassType( Weights ) == ERTPSGrassType::Normal );
    Weights.Dry = 0.55f;
    TestTrue( TEXT( "The greater qualifying weight selects dry grass" ),
        URTPSVegetationGridSubsystem::ResolveLandscapeGrassType( Weights ) == ERTPSGrassType::Dry );
    Weights.Normal = 0.49f;
    Weights.Dry = 0.49f;
    TestFalse( TEXT( "Below-threshold weights defer to the existing distribution" ),
        URTPSVegetationGridSubsystem::ResolveLandscapeGrassType( Weights ).IsSet() );

    UStaticMesh* Mesh = LoadObject<UStaticMesh>( nullptr,
        TEXT( "/Game/ThirdPerson/Maps/_GENERATED/Su/SM_Grass.SM_Grass" ) );
    UMaterialInterface* Material = LoadObject<UMaterialInterface>( nullptr, TEXT( "/Game/Materials/M_Grass3.M_Grass3" ) );
    UWorld* World = UWorld::CreateWorld( EWorldType::Game, false );
    if( !TestNotNull( TEXT( "World" ), World ) )
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        if( World )
        {
            World->DestroyWorld( false );
        }
    };

    auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>();
    auto* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();
    if( !TestNotNull( TEXT( "Vegetation grid" ), Grid ) || !TestNotNull( TEXT( "Stump subsystem" ), Stumps )
        || !TestNotNull( TEXT( "Grass mesh" ), Mesh ) || !TestNotNull( TEXT( "Grass material" ), Material ) )
    {
        return false;
    }

    const FIntPoint Overlap( 20, -20 );
    FActorSpawnParameters FirstBakeParameters;
    FirstBakeParameters.Name = TEXT( "GrassBakeA" );
    auto* FirstBake = World->SpawnActor<ARTPSGrassLandscapeData>( FirstBakeParameters );
    FActorSpawnParameters SecondBakeParameters;
    SecondBakeParameters.Name = TEXT( "GrassBakeB" );
    auto* SecondBake = World->SpawnActor<ARTPSGrassLandscapeData>( SecondBakeParameters );
    if( !TestNotNull( TEXT( "First Landscape bake" ), FirstBake )
        || !TestNotNull( TEXT( "Second Landscape bake" ), SecondBake ) )
    {
        return false;
    }
    FirstBake->BakedWeights.FindOrAdd( Overlap ).Normal = 1.0f;
    SecondBake->BakedWeights.FindOrAdd( Overlap ).Dry = 0.8f;
    const auto CheckBake = [&]( const TCHAR* Description, const ARTPSGrassLandscapeData* ExpectedBake,
        float ExpectedNormal, float ExpectedDry )
    {
        FRTPSGrassLayerWeights Actual;
        const auto* Chosen = Grid->GetLandscapeGrassWeights( Overlap, Actual );
        TestTrue( Description, Chosen == ExpectedBake );
        TestEqual( TEXT( "Normal weight comes from the selected bake" ), Actual.Normal, ExpectedNormal );
        TestEqual( TEXT( "Dry weight comes from the same bake" ), Actual.Dry, ExpectedDry );
    };
    Grid->AddLandscapeGrassData( *FirstBake );
    Grid->AddLandscapeGrassData( *SecondBake );
    CheckBake( TEXT( "Equal priority selects the first stable actor path" ), FirstBake, 1.0f, 0.0f );
    Grid->RemoveLandscapeGrassData( *FirstBake );
    Grid->RemoveLandscapeGrassData( *SecondBake );
    Grid->AddLandscapeGrassData( *SecondBake );
    Grid->AddLandscapeGrassData( *FirstBake );
    CheckBake( TEXT( "Reversed registration preserves the winner" ), FirstBake, 1.0f, 0.0f );
    SecondBake->BakePriority = 1;
    CheckBake( TEXT( "Higher priority beats actor path and raw weight" ), SecondBake, 0.0f, 0.8f );
    Grid->RemoveLandscapeGrassData( *SecondBake );
    CheckBake( TEXT( "Removing the winner reveals the other bake" ), FirstBake, 1.0f, 0.0f );
    Grid->RemoveLandscapeGrassData( *FirstBake );
    CheckBake( TEXT( "A map without bakes has no Landscape sample" ), nullptr, 0.0f, 0.0f );

    AActor* Owner = World->SpawnActor<AActor>();
    auto* Instances = NewObject<UInstancedStaticMeshComponent>( Owner );
    Owner->SetRootComponent( Instances );
    Owner->AddInstanceComponent( Instances );
    Instances->SetStaticMesh( Mesh );
    Instances->SetMaterial( 0, Material );

    const FIntPoint Source( -1, -1 );
    const FIntPoint Neighbor( 0, -1 );
    const FIntPoint Empty( -1, -2 );
    const FIntPoint Diagonal( 0, -2 );
    const auto Root = []( const FIntPoint& Coordinates )
    {
        return FVector( FRTPSGrassGrid::CellToWorldCenter( Coordinates ), 42.0 );
    };
    const int32 NeighborIndex = Instances->AddInstance( FTransform( Root( Neighbor ) ), true );
    Instances->AddInstance( FTransform( Root( Source ) ), true );
    Instances->AddInstance( FTransform( Root( Diagonal ) ), true );
    Instances->RegisterComponent();
    Instances->UpdateBounds();
    Grid->SetCellMoisture( Root( Source ), 1.0f );
    Grid->SetCellMoisture( Root( Neighbor ), 1.0f );
    if( !TestTrue( TEXT( "Test source ignites" ), Grid->TryIgniteCell( Root( Source ) ) ) )
    {
        return false;
    }

    const auto CheckType = [&]( const TCHAR* Description, const FIntPoint& Coordinates, ERTPSGrassType Type )
    {
        const FRTPSGrassMapCell* Cell = Grid->GrassMap.FindCell( Coordinates );
        return TestTrue( Description, Cell && Cell->Type == Type );
    };
    if( CheckType( TEXT( "Neighbor registered across a negative chunk boundary" ), Neighbor, ERTPSGrassType::Normal ) )
    {
        TestEqual( TEXT( "Neighbor ground height matches its instance" ), Grid->GrassMap.FindCell( Neighbor )->GroundZ, 42.0 );
    }
    CheckType( TEXT( "Stable empty cell registered as None" ), Empty, ERTPSGrassType::None );
    TestNull( TEXT( "Diagonal grass is outside the prepared neighborhood" ), Grid->GrassMap.FindCell( Diagonal ) );
    TestFalse( TEXT( "Preparing a neighbor leaves it unlit" ), Grid->GetCellAtLocation( Root( Neighbor ) ).bBurning );

    Grid->SetCellMoisture( Root( Source ), 0.0f );
    Grid->SetCellMoisture( Root( Neighbor ), 0.0f );
    Grid->PopulateGrassMapNeighborhood( Source, 1.0f, true );
    CheckType( TEXT( "A lit cell retains its ignition type" ), Source, ERTPSGrassType::Normal );
    CheckType( TEXT( "An unlit neighbor reflects changed moisture" ), Neighbor, ERTPSGrassType::Dry );
    TestNull( TEXT( "While PCG runs, a zero-count cell is unknown" ), Grid->GrassMap.FindCell( Empty ) );

    Stumps->Track( Instances, NeighborIndex, 0.25f, World->GetTimeSeconds() );
    Grid->RememberCut( Root( Neighbor ), 0.25f );
    Grid->InvalidateDistribution();
    Grid->PopulateGrassMapNeighborhood( Source, 1.0f, false );
    CheckType( TEXT( "A remaining stump still has fuel" ), Neighbor, ERTPSGrassType::Dry );
    TestEqual( TEXT( "Cut fuel is refreshed" ), Grid->GetCellAtLocation( Root( Neighbor ) ).Fuel, 0.25f );

    TArray<int32> Removed = { NeighborIndex };
    Stumps->RemoveGrassInstances( *Instances, Removed );
    Instances->UpdateBounds();
    Grid->PopulateGrassMapNeighborhood( Source, 1.0f, false );
    CheckType( TEXT( "Removing the last stump produces a known empty cell" ), Neighbor, ERTPSGrassType::None );

    const FIntPoint Expired( 1, -1 );
    Grid->RememberCut( Root( Expired ), 0.25f );
    const auto SetCutAge = [&]( const FIntPoint& Cell, double Age )
    {
        const FVector Position = Root( Cell );
        const FIntVector Key( FMath::RoundToInt( Position.X * 10.0 ), FMath::RoundToInt( Position.Y * 10.0 ),
            FMath::RoundToInt( Position.Z * 10.0 ) );
        Grid->CutChunks.FindChecked( Grid->ChunkCoordinates( FVector2D( Position ) ) ).FindChecked( Key ).CutTime =
            World->GetTimeSeconds() - Age;
    };
    SetCutAge( Neighbor, 3.5 );
    SetCutAge( Expired, 5.0 );

    Instances->AddInstance( FTransform( Root( Neighbor ) ), true );
    Instances->AddInstance( FTransform( Root( Expired ) ), true );
    Instances->UpdateBounds();
    Grid->PopulateGrassMapNeighborhood( Source, 1.0f, false );
    TestNull( TEXT( "The regenerated instance is unknown until restoration" ), Grid->GrassMap.FindCell( Neighbor ) );
    const FIntPoint Distant( 10, 10 );
    Grid->PopulateGrassMapCell( Distant, 1.0f, false );
    CheckType( TEXT( "An unrelated cell remains available during restoration" ), Distant, ERTPSGrassType::None );
    World->GetTimerManager().ClearTimer( Grid->RestoreTimer );
    Grid->RestoreGeneratedGrass();
    Grid->PopulateGrassMapNeighborhood( Source, 1.0f, false );
    CheckType( TEXT( "The neighborhood is populated again after restoration" ), Neighbor, ERTPSGrassType::Dry );
    TestEqual( TEXT( "The regenerated grass restores the cut fuel" ), Grid->GetCellAtLocation( Root( Neighbor ) ).Fuel, 0.25f );
    TestEqual( TEXT( "An expired root is removed in the restore pass" ),
        Grid->GetCellAtLocation( Root( Expired ) ).InstanceCount, 0 );

    const auto CheckRestoredScale = [&]()
    {
        for( int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index )
        {
            FTransform Transform;
            if( Instances->GetInstanceTransform( Index, Transform, true ) && Transform.GetLocation() == Root( Neighbor ) )
            {
                return TestEqual( TEXT( "Mid-fade root restores its scale from the original cut time" ),
                    Transform.GetScale3D().X, 0.505, 0.0001 );
            }
        }
        AddError( TEXT( "The live stump root is missing" ) );
        return false;
    };
    CheckRestoredScale();
    Grid->QueueGrassRestore( Instances );
    Grid->QueueGrassRestore( Instances );
    TestEqual( TEXT( "Repeated requests coalesce per component" ), Grid->PendingRestore.Num(), 1 );
    World->GetTimerManager().ClearTimer( Grid->RestoreTimer );
    Grid->RestoreGeneratedGrass();
    CheckRestoredScale();
    TestTrue( TEXT( "Restoration preserves the source fire" ), Grid->GetCellAtLocation( Root( Source ) ).bBurning );
    TSet<FIntPoint> DirtyCells;
    Grid->GrassState.ConsumeDirtyCells( DirtyCells );
    TestTrue( TEXT( "The live subsystem applies transitions without queuing dirty cells" ), DirtyCells.IsEmpty() );

    Grid->QueueGrassRestore( Instances );
    const FTimerHandle FireTimer = Grid->FireTimer;
    const FTimerHandle RestoreTimer = Grid->RestoreTimer;
    FTimerManager& Timers = World->GetTimerManager();
    TestTrue( TEXT( "Fire and restore timers are registered before world shutdown" ),
        Timers.TimerExists( FireTimer ) && Timers.TimerExists( RestoreTimer ) );
    TestFalse( TEXT( "The world has a pending restore before shutdown" ), Grid->PendingRestore.IsEmpty() );
    TestFalse( TEXT( "The world has remembered cuts before shutdown" ), Grid->CutChunks.IsEmpty() );

    World->DestroyWorld( false );
    World = nullptr;

    TestFalse( TEXT( "Fire and restore timers are cleared when the world ends" ),
        Timers.TimerExists( FireTimer ) || Timers.TimerExists( RestoreTimer ) );
    TestTrue( TEXT( "Shutdown releases queued PCG components" ), Grid->PendingRestore.IsEmpty() );
    TestTrue( TEXT( "Shutdown releases remembered cut roots" ), Grid->CutChunks.IsEmpty() );
    TestFalse( TEXT( "Shutdown releases grass state" ), Grid->GrassState.HasCells() );
    TestFalse( TEXT( "Shutdown unbinds the grass index delegate" ),
        FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.IsBoundToObject( Grid ) );
    TestFalse( TEXT( "Shutdown unbinds the stump index delegate" ),
        FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.IsBoundToObject( Stumps ) );
    TestFalse( TEXT( "Shutdown unbinds level delegates" ),
        FWorldDelegates::LevelAddedToWorld.IsBoundToObject( Grid )
        || FWorldDelegates::LevelRemovedFromWorld.IsBoundToObject( Grid ) );
    return true;
}

#endif
