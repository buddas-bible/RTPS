#include "Grass/RTPSGrassFireEffects.h"

#include "Containers/Map.h"
#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassFire.h"


#pragma region Effect Selection

void FRTPSGrassFireEffects::SelectEffects(
    const FRTPSGrassMap& GrassMap,
    const FRTPSGrassFire& GrassFire,
    const FVector& ViewerLocation,
    FRTPSGrassFireEffectSelection& OutSelection )
{
    TArray<FRTPSGrassFireEffectCell> Candidates;

    CollectCandidates(
        GrassMap,
        GrassFire,
        ViewerLocation,
        FarDistanceCm,
        Candidates
    );

    SelectNearEffects(
        Candidates,
        ViewerLocation,
        OutSelection.NearEffects
    );

    SelectFarEffects(
        Candidates,
        ViewerLocation,
        OutSelection.FarEffects
    );
}

#pragma endregion

#pragma region Near Effects

void FRTPSGrassFireEffects::SelectNearEffects(
    const TArray<FRTPSGrassFireEffectCell>& Candidates,
    const FVector& ViewerLocation,
    TArray<FRTPSGrassFireEffectCell>& OutNearEffects )
{
    OutNearEffects.Reset();

    if( ViewerLocation.ContainsNaN() )
    {
        return;
    }

    const double NearDistanceSquared = FMath::Square( NearDistanceCm );

    OutNearEffects.Reserve(
        FMath::Min( Candidates.Num(), MaxNearEffects )
    );

    for( const FRTPSGrassFireEffectCell& Candidate : Candidates )
    {
        if( OutNearEffects.Num() >= MaxNearEffects )
        {
            break;
        }

        const double DistanceSquared = FVector::DistSquaredXY( ViewerLocation, Candidate.Location );

        if( DistanceSquared > NearDistanceSquared )
        {
            break;
        }

        OutNearEffects.Add( Candidate );
    }
}

#pragma endregion

#pragma region Far Effects

void FRTPSGrassFireEffects::SelectFarEffects(
    const TArray<FRTPSGrassFireEffectCell>& Candidates,
    const FVector& ViewerLocation,
    TArray<FRTPSGrassFireEffectGroup>& OutFarEffects )
{
    OutFarEffects.Reset();
    if( ViewerLocation.ContainsNaN() )
    {
        return;
    }

    const double NearDistanceSquared = FMath::Square( NearDistanceCm );
    const double FarDistanceSquared = FMath::Square( FarDistanceCm );
    TMap<FIntPoint, FVector> Ungrouped;
    for( const FRTPSGrassFireEffectCell& Candidate : Candidates )
    {
        const double DistanceSquared = FVector::DistSquaredXY( ViewerLocation, Candidate.Location );
        if( !Candidate.Location.ContainsNaN() && DistanceSquared > NearDistanceSquared && DistanceSquared <= FarDistanceSquared )
        {
            Ungrouped.Add( Candidate.Coordinates, Candidate.Location );
        }
    }

    const auto TileFor = []( const FIntPoint& Cell )
    {
        return FIntPoint( FMath::FloorToInt( static_cast<double>( Cell.X ) / FarGroupResolution ),
            FMath::FloorToInt( static_cast<double>( Cell.Y ) / FarGroupResolution ) );
    };
    const auto ComesBefore = []( const FIntPoint& A, const FIntPoint& B )
    {
        return A.X < B.X || ( A.X == B.X && A.Y < B.Y );
    };

    TArray<FIntPoint> Queue;
    while( !Ungrouped.IsEmpty() )
    {
        const auto Seed = Ungrouped.CreateConstIterator();
        FIntPoint Key = Seed.Key();
        const FIntPoint Tile = TileFor( Key );
        FVector LocationSum = Seed.Value();
        Ungrouped.Remove( Key );
        Queue.Reset();
        Queue.Add( Key );
        for( int32 Index = 0; Index < Queue.Num(); ++Index )
        {
            const FIntPoint Cell = Queue[Index];
            if( ComesBefore( Cell, Key ) )
            {
                Key = Cell;
            }
            for( const FIntPoint& Offset : FRTPSGrassGrid::CardinalNeighbors )
            {
                const FIntPoint Neighbor = Cell + Offset;
                FVector Location;
                if( TileFor( Neighbor ) == Tile && Ungrouped.RemoveAndCopyValue( Neighbor, Location ) )
                {
                    LocationSum += Location;
                    Queue.Add( Neighbor );
                }
            }
        }

        OutFarEffects.Add( { Key, LocationSum / Queue.Num(), Queue.Num() } );
    }

    OutFarEffects.Sort( [&]( const FRTPSGrassFireEffectGroup& A, const FRTPSGrassFireEffectGroup& B )
    {
        const double DistanceA = FVector::DistSquaredXY( ViewerLocation, A.Location );
        const double DistanceB = FVector::DistSquaredXY( ViewerLocation, B.Location );
        return DistanceA == DistanceB ? ComesBefore( A.Coordinates, B.Coordinates ) : DistanceA < DistanceB;
    } );
    if( OutFarEffects.Num() > MaxFarEffects )
    {
        OutFarEffects.SetNum( MaxFarEffects, EAllowShrinking::No );
    }
}

#pragma endregion

#pragma region Effect Collection

void FRTPSGrassFireEffects::CollectCandidates(
    const FRTPSGrassMap& GrassMap,
    const FRTPSGrassFire& GrassFire,
    const FVector& ViewerLocation,
    double MaxDistance,
    TArray<FRTPSGrassFireEffectCell>& OutCandidates )
{
    OutCandidates.Reset();

    if( ViewerLocation.ContainsNaN() ||
        !FMath::IsFinite( MaxDistance ) ||
        MaxDistance <= 0.0 )
    {
        return;
    }

    const double MaxDistanceSquared = FMath::Square( MaxDistance );

    for( const FIntPoint& Coordinates : GrassFire.GetBurningCells() )   // 현재 연소 중인 격자 조회
    {
        const FRTPSGrassMapCell* MapCell = GrassMap.FindCell( Coordinates );    // 잔디 종류 및 지면 높이 조회

        if( !MapCell || MapCell->Type == ERTPSGrassType::None )
        {
            continue;
        }

        const FVector2D Center = FRTPSGrassGrid::CellToWorldCenter( Coordinates );  // 격자 중심으로 월드 좌표 계산

        const FVector Location( Center.X, Center.Y, MapCell->GroundZ );

        if( Location.ContainsNaN() || FVector::DistSquaredXY( ViewerLocation, Location ) > MaxDistanceSquared )
        {
            continue;
        }

        FRTPSGrassFireEffectCell Candidate;
        Candidate.Coordinates = Coordinates;
        Candidate.Location = Location;
        Candidate.BurnProgress = GrassFire.GetBurnProgress( Coordinates );

        OutCandidates.Add( Candidate );         // 화재 효과 후보 등록
    }

    // 화재 효과 후보 정렬
    OutCandidates.Sort(
    [&ViewerLocation](
        const FRTPSGrassFireEffectCell& A,
        const FRTPSGrassFireEffectCell& B )
    {
        const double DistanceA = FVector::DistSquaredXY( ViewerLocation, A.Location );
        const double DistanceB = FVector::DistSquaredXY( ViewerLocation, B.Location );

        if( DistanceA != DistanceB )
        {
            return DistanceA < DistanceB;
        }

        if( A.Coordinates.X != B.Coordinates.X )
        {
            return A.Coordinates.X < B.Coordinates.X;
        }

        return A.Coordinates.Y < B.Coordinates.Y;
    }
    );
}

#pragma endregion
