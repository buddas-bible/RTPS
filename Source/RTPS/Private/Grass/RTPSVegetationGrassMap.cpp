#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Grass/RTPSGrassLandscapeData.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "PCGComponent.h"
#include "PCGManagedResource.h"
#include "PCGSubsystem.h"

namespace
{
DEFINE_LOG_CATEGORY_STATIC( LogRTPSGrassMap, Log, All );

TOptional<ERTPSGrassType> ReadPCGGrassType( const UActorComponent& Component )
{
    // A mask wins if tags overlap. Normal takes precedence over Dry.
    if( Component.ComponentHasTag( TEXT( "RTPS.Grass.None" ) ) )
    {
        return ERTPSGrassType::None;
    }
    if( Component.ComponentHasTag( TEXT( "RTPS.Grass.Normal" ) ) )
    {
        return ERTPSGrassType::Normal;
    }
    if( Component.ComponentHasTag( TEXT( "RTPS.Grass.Dry" ) ) )
    {
        return ERTPSGrassType::Dry;
    }
    return {};
}
}

void URTPSVegetationGridSubsystem::FPCGGrassCell::Add( ERTPSGrassType InType, double InGroundZ, int32 InRootCount,
    ERTPSGrassDataSource InSource )
{
    if( RootCount == 0 || ( InSource == ERTPSGrassDataSource::PCG && Source != InSource ) )
    {
        Type = InType;
        GroundZ = InGroundZ;
        Source = InSource;
        RootCount = InRootCount;
        return;
    }
    if( InSource != Source )
    {
        return;
    }
    if( InType < Type )
    {
        Type = InType;
        GroundZ = InGroundZ;
    }
    else if( InType == Type )
    {
        GroundZ = FMath::Min( GroundZ, InGroundZ );
    }
    RootCount += InRootCount;
}

void URTPSVegetationGridSubsystem::AddLandscapeGrassData( ARTPSGrassLandscapeData& Data )
{
    if( Data.GetWorld() == GetWorld() )
    {
        LandscapeGrassSources.Add( &Data );
        ScheduleGrassTypeRefresh();
    }
}

void URTPSVegetationGridSubsystem::RemoveLandscapeGrassData( ARTPSGrassLandscapeData& Data )
{
    LandscapeGrassSources.Remove( &Data );
    ScheduleGrassTypeRefresh();
}

const ARTPSGrassLandscapeData* URTPSVegetationGridSubsystem::GetLandscapeGrassWeights(
    const FIntPoint& Coordinates, FRTPSGrassLayerWeights& Weights ) const
{
    const ARTPSGrassLandscapeData* Selected = nullptr;
    for( const auto& Entry : LandscapeGrassSources )
    {
        FRTPSGrassLayerWeights Sample;
        const ARTPSGrassLandscapeData* Data = Entry.Get();
        if( !Data || ( Selected && Data->GetBakePriority() < Selected->GetBakePriority() )
            || !Data->GetBakedWeights( Coordinates, Sample )
            || !FMath::IsFinite( Sample.Normal ) || !FMath::IsFinite( Sample.Dry ) )
        {
            continue;
        }
        if( Selected && Data->GetBakePriority() == Selected->GetBakePriority() )
        {
            const FString CandidatePath = Data->GetPathName();
            const FString SelectedPath = Selected->GetPathName();
            const bool bCandidateFirst = CandidatePath.Compare( SelectedPath, ESearchCase::CaseSensitive ) < 0;
            if( Sample.Normal != Weights.Normal || Sample.Dry != Weights.Dry )
            {
                const FString& First = bCandidateFirst ? CandidatePath : SelectedPath;
                const FString& Second = bCandidateFirst ? SelectedPath : CandidatePath;
                auto& Reported = ReportedLandscapeWeightConflicts.FindOrAdd( First );
                if( !Reported.Contains( Second ) )
                {
                    Reported.Add( Second );
                    UE_LOG( LogRTPSGrassMap, Warning,
                        TEXT( "Conflicting Landscape grass bakes at (%d, %d), priority %d. %s precedes %s." ),
                        Coordinates.X, Coordinates.Y, Data->GetBakePriority(), *First, *Second );
                }
            }
            if( !bCandidateFirst )
            {
                continue;
            }
        }
        Weights = Sample;
        Selected = Data;
    }
    return Selected;
}

TOptional<ERTPSGrassType> URTPSVegetationGridSubsystem::ResolveLandscapeGrassType( const FRTPSGrassLayerWeights& Weights )
{
    constexpr float MinimumWeight = 0.5f;
    if( !FMath::IsFinite( Weights.Normal ) || !FMath::IsFinite( Weights.Dry )
        || FMath::Max( Weights.Normal, Weights.Dry ) < MinimumWeight )
    {
        return {};
    }
    return Weights.Dry > Weights.Normal ? ERTPSGrassType::Dry : ERTPSGrassType::Normal;
}

void URTPSVegetationGridSubsystem::TrackPCGGrassSource( UPCGComponent& PCG )
{
    if( PCGGrassSources.Contains( &PCG ) )
    {
        return;
    }
    PCGGrassSources.Add( &PCG );
    PCG.OnPCGGraphStartGeneratingDelegate.AddUObject( this, &ThisClass::InvalidatePCGGrassSource );
    PCG.OnPCGGraphCleanedDelegate.AddUObject( this, &ThisClass::InvalidatePCGGrassSource );
    PCG.OnPCGGraphGeneratedDelegate.AddUObject( this, &ThisClass::RefreshPCGGrassSource );
    if( !PCG.IsGenerating() && !PCG.IsCleaningUp() && PCG.bGenerated )
    {
        RefreshPCGGrassSource( &PCG );
    }
}

void URTPSVegetationGridSubsystem::UntrackPCGGrassSource( UPCGComponent& PCG )
{
    PCG.OnPCGGraphStartGeneratingDelegate.RemoveAll( this );
    PCG.OnPCGGraphCleanedDelegate.RemoveAll( this );
    PCG.OnPCGGraphGeneratedDelegate.RemoveAll( this );
    InvalidatePCGGrassSource( &PCG );
    PCGGrassSources.Remove( &PCG );
}

void URTPSVegetationGridSubsystem::InvalidatePCGGrassSource( UPCGComponent* PCG )
{
    FPCGGrassSource& Source = PCGGrassSources.FindChecked( PCG );
    Source.bAwaitingGeneration = true;
    ScheduleGrassTypeRefresh();
    for( const auto& Cell : Source.Cells )
    {
        GrassMap.RemoveCell( Cell.Key );
    }
    InvalidateDistribution();
}

void URTPSVegetationGridSubsystem::RefreshPCGGrassSource( UPCGComponent* PCG )
{
    InvalidatePCGGrassSource( PCG );
    FPCGGrassSource& Source = PCGGrassSources.FindChecked( PCG );
    Source.Cells.Reset();
    Source.GrassBounds = FBox2D( ForceInit );
    Source.bAwaitingGeneration = false;
    bSpatialIndexDirty = true;

    TOptional<ERTPSGrassType> DefaultType = ReadPCGGrassType( *PCG );
    if( const UPCGComponent* Original = PCG->GetConstOriginalComponent(); Original && !DefaultType.IsSet() )
    {
        DefaultType = ReadPCGGrassType( *Original );
    }

    TMap<FIntPoint, FPCGGrassCell> LandscapeCells;
    PCG->ForEachConstManagedResource( [this, &Source, &LandscapeCells, DefaultType]( const UPCGManagedResource* Resource )
    {
        const UPCGManagedISMComponent* Managed = Cast<UPCGManagedISMComponent>( Resource );
        UInstancedStaticMeshComponent* Component = Managed ? Managed->GetComponent() : nullptr;
        if( !IsValid( Component ) || !Component->IsRegistered() || Managed->IsMarkedUnused()
            || Component->GetWorld() != GetWorld() || !GetGrassMaterial( *Component ) )
        {
            return;
        }
        const FBox Bounds = Component->Bounds.GetBox();
        Source.GrassBounds += FBox2D( FVector2D( Bounds.Min ), FVector2D( Bounds.Max ) );

        TOptional<ERTPSGrassType> Type = ReadPCGGrassType( *Component );
        if( !Type.IsSet() )
        {
            Type = DefaultType;
        }
        BindFireState(*Component);
        FRootIndex& Roots = RootIndices.FindOrAdd(Component);
        Roots.Cells.Reset();
        Roots.Keys.SetNumUninitialized(Component->GetInstanceCount());
        Roots.Transform = Component->GetComponentTransform();
        const bool bCollect = Type.IsSet() || !LandscapeGrassSources.IsEmpty();
        if( Component->GetInstanceCount() == 0 )
        {
            return;
        }
        // The graph has finished. Sample its original roots before queued cut/fire restoration.
        for( int32 Index = 0; Index < Component->GetInstanceCount(); ++Index )
        {
            FTransform Transform;
            if( Component->GetInstanceTransform( Index, Transform, true ) )
            {
                const FVector Root = Transform.GetLocation();
                const FIntPoint Coordinates = CellCoordinates( Root );
                Roots.Keys[Index] = Coordinates;
                Roots.Cells.FindOrAdd(Coordinates).Add(Index);
                if (!bCollect) continue;
                if( Type.IsSet() )
                {
                    Source.Cells.FindOrAdd( Coordinates ).Add( *Type, Root.Z, 1 );
                }
                else
                {
                    LandscapeCells.FindOrAdd( Coordinates ).Add( ERTPSGrassType::Normal, Root.Z, 1 );
                }
            }
        }
    } );
    for( const auto& Entry : LandscapeCells )
    {
        FRTPSGrassLayerWeights Weights;
        if( GetLandscapeGrassWeights( Entry.Key, Weights ) )
        {
            // Keep the generated roots for this baked cell. Resolve the current bake when queried.
            Source.Cells.FindOrAdd( Entry.Key ).Add( ERTPSGrassType::Normal, Entry.Value.GroundZ,
                Entry.Value.RootCount, ERTPSGrassDataSource::Landscape );
        }
    }
    for( const auto& Cell : Source.Cells )
    {
        GrassMap.RemoveCell( Cell.Key );
    }
}

bool URTPSVegetationGridSubsystem::GetAuthoredGrassCell( const FIntPoint& Coordinates, FPCGGrassCell& OutCell ) const
{
    for( const auto& Entry : PCGGrassSources )
    {
        if( const UPCGComponent* PCG = Entry.Key.Get() )
        {
            const FPCGGrassCell* Cell = Entry.Value.Cells.Find( Coordinates );
            const bool bPending = Entry.Value.bAwaitingGeneration || PCG->IsGenerating() || PCG->IsCleaningUp();
            if( bPending )
            {
                const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin( Coordinates );
                const FBox2D CellBounds( Min, Min + FVector2D( FRTPSGrassGrid::CellSizeCm ) );
                if( Cell || ( Entry.Value.GrassBounds.bIsValid && Entry.Value.GrassBounds.Intersect( CellBounds ) )
                    || ( ReadPCGGrassType( *PCG ).IsSet() && PCG->GetGridBounds().IsInsideXY(
                        FVector( FRTPSGrassGrid::CellToWorldCenter( Coordinates ), 0.0 ) ) ) )
                {
                    return false;
                }
            }
            if( Cell )
            {
                OutCell.Add( Cell->Type, Cell->GroundZ, Cell->RootCount, Cell->Source );
            }
        }
    }
    if( OutCell.RootCount > 0 && OutCell.Source == ERTPSGrassDataSource::Landscape )
    {
        FRTPSGrassLayerWeights Weights;
        const auto Type = GetLandscapeGrassWeights( Coordinates, Weights ) ? ResolveLandscapeGrassType( Weights )
            : TOptional<ERTPSGrassType>();
        if( Type.IsSet() )
        {
            OutCell.Type = *Type;
        }
        else
        {
            OutCell = FPCGGrassCell{};
        }
    }
    return true;
}

FRTPSGrassMapSample URTPSVegetationGridSubsystem::GetGrassMapSample( FVector WorldLocation )
{
    FRTPSGrassMapSample Result;
    Result.Coordinates = CellCoordinates( WorldLocation );
    Result.ChunkCoordinates = FRTPSGrassGrid::CellToChunk( Result.Coordinates );
    Result.LocalCoordinates = FRTPSGrassGrid::CellToLocal( Result.Coordinates );
    FRTPSGrassLayerWeights Weights;
    if( const auto* Data = GetLandscapeGrassWeights( Result.Coordinates, Weights ) )
    {
        Result.bHasLandscapeWeights = true;
        Result.LandscapeDataPath = Data->GetPathName();
    }
    Result.LandscapeNormalWeight = Weights.Normal;
    Result.LandscapeDryWeight = Weights.Dry;
    PopulateGrassMapCell( Result.Coordinates, GetDefaultGrassMoisture(), IsPCGExecuting() );
    if( const FRTPSGrassMapCell* Cell = GrassMap.FindCell( Result.Coordinates ) )
    {
        Result.Type = Cell->Type;
        Result.GroundZ = Cell->GroundZ;
        Result.Source = Cell->Source;
        if( Cell->Source != ERTPSGrassDataSource::Distribution )
        {
            FPCGGrassCell Authored;
            GetAuthoredGrassCell( Result.Coordinates, Authored );
            Result.AuthoredRootCount = Authored.RootCount;
        }
    }
    return Result;
}

const URTPSVegetationGridSubsystem::FCachedGrassDistribution& URTPSVegetationGridSubsystem::GetCachedGrassDistribution(
    const FIntPoint& Coordinates )
{
    FCachedGrassDistribution& Cell = GrassDistribution.FindOrAdd( Coordinates );
    if (const auto* Burn = GrassState.FindCell(Coordinates);
        Burn && Burn->FireState == ERTPSGrassFireState::Consumed)
    {
        Cell = FCachedGrassDistribution{};
        Cell.Revision = DistributionRevision;
        return Cell;
    }
    if( Cell.Revision != DistributionRevision )
    {
        Cell = FCachedGrassDistribution{};

        UWorld* World = GetWorld();
        URTPSGrassStumpSubsystem* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();

        const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin( Coordinates );
        const FVector2D Max = Min + FVector2D( FRTPSGrassGrid::CellSizeCm );

        for( UInstancedStaticMeshComponent* Component : QueryGrassComponents( FBox2D( Min, Max ) ) )
        {
            if( !IsValid( Component ) || Component->GetWorld() != World || !Component->IsRegistered()
                || !GetGrassMaterial( *Component ) )
            {
                continue;
            }

            const FBox Bounds = Component->Bounds.GetBox().ExpandBy( 1.0 );
            const FBox Region( FVector( Min.X, Min.Y, Bounds.Min.Z ), FVector( Max.X, Max.Y, Bounds.Max.Z ) );
            if( !Bounds.Intersect( Region ) )
            {
                continue;
            }

            for( const int32 Index : QueryGrassRoots(*Component, Region) )
            {
                FTransform Transform;
                if( !Component->GetInstanceTransform( Index, Transform, true )
                    || CellCoordinates( Transform.GetLocation() ) != Coordinates )
                {
                    continue;
                }
                if( Cell.InstanceCount++ == 0 )
                {
                    Cell.GroundZ = Transform.GetLocation().Z;
                }
                const float Remaining = Stumps->GetRemainingFraction( Component, Index );
                Cell.StumpCount += Remaining < 1.0f;
                Cell.Fuel += Remaining;
                if( Remaining < 1.0f )
                {
                    Cell.StumpFuel += Remaining;
                }
            }
        }

        Cell.Revision = DistributionRevision;
    }
    return Cell;
}

ERTPSGrassType URTPSVegetationGridSubsystem::ClassifyGrass( float Moisture )
{
    // Keep the current moisture classification until the world provides an authored grass type.
    constexpr float DryMoistureLimit = 0.2f;
    return Moisture <= DryMoistureLimit ? ERTPSGrassType::Dry : ERTPSGrassType::Normal;
}

bool URTPSVegetationGridSubsystem::IsPCGExecuting() const
{
    const UPCGSubsystem* PCG = UPCGSubsystem::GetInstance( GetWorld() );
    return PCG && PCG->IsAnyGraphCurrentlyExecuting();
}

void URTPSVegetationGridSubsystem::PopulateGrassMapCell(
    const FIntPoint& Coordinates, float DefaultMoisture, bool bPCGExecuting )
{
    // Generated instances can still contain roots that the restore pass will remove or shorten.
    FPCGGrassCell Authored;
    if( IsGrassRestorePending( Coordinates ) || !GetAuthoredGrassCell( Coordinates, Authored ) )
    {
        GrassMap.RemoveCell( Coordinates );
        return;
    }

    const FCachedGrassDistribution& Distribution = GetCachedGrassDistribution( Coordinates );
    if( Authored.RootCount == 0 && Distribution.InstanceCount == 0 && bPCGExecuting )
    {
        GrassMap.RemoveCell( Coordinates );
        return;
    }

    FRTPSGrassMapCell Cell;
    Cell.GroundZ = Distribution.GroundZ;
    Cell.Fuel = Distribution.Fuel;
    if( Authored.RootCount > 0 )
    {
        Cell.Type = Authored.Type;
        Cell.GroundZ = Authored.GroundZ;
        Cell.Source = Authored.Source;
        if( Cell.Type == ERTPSGrassType::None )
        {
            Cell.Fuel = 0.0f;
        }
    }
    else if( Distribution.InstanceCount > 0 )
    {
        FRTPSGrassLayerWeights Weights;
        const auto TerrainType = GetLandscapeGrassWeights( Coordinates, Weights ) ?
            ResolveLandscapeGrassType( Weights ) : TOptional<ERTPSGrassType>();
        const FRTPSGrassStateCell* Fire = GrassState.FindCell( Coordinates );
        if( TerrainType.IsSet() )
        {
            Cell.Type = *TerrainType;
            Cell.Source = ERTPSGrassDataSource::Landscape;
        }
        else if( Fire && ( Fire->IsBurnt() || Fire->FireState == ERTPSGrassFireState::Burning ) )
        {
            Cell.Type = Fire->IgnitionType;
        }
        else
        {
            const float* Override = MoistureOverrides.Find( Coordinates );
            Cell.Type = ClassifyGrass( Override ? *Override : DefaultMoisture );
        }
    }

    const FRTPSGrassMapCell* Previous = GrassMap.FindCell( Coordinates );
    if( !Previous || Previous->Type != Cell.Type || Previous->GroundZ != Cell.GroundZ
        || Previous->Fuel != Cell.Fuel || Previous->Source != Cell.Source )
    {
        GrassMap.SetCell( Coordinates, Cell );
    }
}
