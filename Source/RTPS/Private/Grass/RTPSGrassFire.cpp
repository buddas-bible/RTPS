#include "Grass/RTPSGrassFire.h"

#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassState.h"

#pragma region Constructor

FRTPSGrassFire::FRTPSGrassFire( const FRTPSGrassMap& InGrassMap, FRTPSGrassState& InGrassState )
    : GrassMap( InGrassMap ) , GrassState( InGrassState )
{
}

#pragma endregion

#pragma region Ignition

int32 FRTPSGrassFire::IgniteSphere( const FVector& Origin, double Radius )
{
    if( !FMath::IsFinite( Radius ) || Radius <= 0.0 )
    {
        return 0;
    }

    const FVector2D OriginXY( Origin );
    const FVector2D Extent( Radius, Radius );

    const FIntPoint MinCell = FRTPSGrassGrid::WorldToCell( OriginXY - Extent );
    const FIntPoint MaxCell = FRTPSGrassGrid::WorldToCell( OriginXY + Extent );

    const double RadiusSquared = FMath::Square( Radius );

    int32 IgnitedCount = 0;

    for( int32 Y = MinCell.Y; Y <= MaxCell.Y; ++Y )
    {
        for( int32 X = MinCell.X; X <= MaxCell.X; ++X )
        {
            const FIntPoint Coordinates( X, Y );

            const FRTPSGrassMapCell* MapCell = GrassMap.FindCell( Coordinates );

            if( !MapCell || MapCell->Type == ERTPSGrassType::None )
            {
                continue;
            }

            const FVector2D CenterXY = FRTPSGrassGrid::CellToWorldCenter( Coordinates );

            const FVector Center( CenterXY.X, CenterXY.Y, MapCell->GroundZ );

            if( FVector::DistSquared( Origin, Center ) > RadiusSquared )
            {
                continue;
            }

            if( TryIgniteCell( Coordinates, LastUpdateTime, OriginXY ) )
            {
                ++IgnitedCount;
            }
        }
    }

    return IgnitedCount;
}

bool FRTPSGrassFire::TryIgniteCell( const FIntPoint& Coordinates )
{
    return TryIgniteCell( Coordinates, LastUpdateTime, FRTPSGrassGrid::CellToWorldCenter( Coordinates ) );
}

bool FRTPSGrassFire::TryIgniteCell( const FIntPoint& Coordinates, double Now, const FVector2D& IgnitionXY,
    TOptional<FIntPoint> SpreadFrom )
{
    const FRTPSGrassMapCell* MapCell = GrassMap.FindCell( Coordinates );
    if( !MapCell || MapCell->Type == ERTPSGrassType::None )
    {
        return false;
    }

    FRTPSGrassStateCell State;
    if( const FRTPSGrassStateCell* Existing = GrassState.FindCell( Coordinates ) )
    {
        State = *Existing;
    }
    const float FuelFraction = 1.0f - State.BurnProgress;
    if( ( State.FireState != ERTPSGrassFireState::Unburned && State.FireState != ERTPSGrassFireState::Extinguished )
        || MapCell->Fuel * FuelFraction <= MinimumFuel )
    {
        return false;
    }

    if( BurningCells.IsEmpty() )
    {
        LastUpdateTime = Now;
    }
    State.FireState = ERTPSGrassFireState::Burning;
    State.ScorchAmount = 1.0f;
    State.IgnitionType = MapCell->Type;
    State.IgnitedAt = Now;
    State.IgnitionXY = IgnitionXY;
    State.SpreadFrom = SpreadFrom;
    State.FuelFractionPerSecond = FuelFraction / BurnDurationSeconds;
    GrassState.SetCell( Coordinates, State );
    BurningCells.Add( Coordinates );
    ScorchNeighbors( Coordinates );
    return true;
}

#pragma endregion

#pragma region Combustion

void FRTPSGrassFire::Update( float DeltaSeconds, const FVector2D& Wind )
{
    if( !FMath::IsFinite( DeltaSeconds ) || DeltaSeconds <= 0.0f )
    {
        return;
    }

    UpdateTo( LastUpdateTime + DeltaSeconds, Wind, []( const FIntPoint& ) {},
        []( const FIntPoint&, const FRTPSGrassStateCell&, float ) {} );
}

void FRTPSGrassFire::UpdateTo( double Now, const FVector2D& Wind,
    TFunctionRef<void( const FIntPoint& )> PrepareNeighborhood,
    TFunctionRef<void( const FIntPoint&, const FRTPSGrassStateCell&, float )> ApplyUpdate )
{
    const double PreviousTick = LastUpdateTime;
    LastUpdateTime = Now;
    const FVector2D ClampedWind = Wind.ContainsNaN() ? FVector2D::ZeroVector : Wind.GetClampedToMaxSize( 1.0 );
    TMap<FIntPoint, FIntPoint> SpreadTargets;

    for( auto It = BurningCells.CreateIterator(); It; ++It )
    {
        const FIntPoint Coordinates = *It;
        const FRTPSGrassStateCell* Existing = GrassState.FindCell( Coordinates );
        if( !Existing || Existing->FireState != ERTPSGrassFireState::Burning )
        {
            It.RemoveCurrent();
            continue;
        }

        PrepareNeighborhood( Coordinates );
        const FRTPSGrassMapCell* MapCell = GrassMap.FindCell( Coordinates );
        if( !MapCell )
        {
            continue;
        }

        FRTPSGrassStateCell State = *Existing;
        const float PreviousProgress = State.BurnProgress;
        if( MapCell->Type == ERTPSGrassType::None )
        {
            // Known absence stops the fire. Missing PCG data leaves its record active.
            State.FireState = ERTPSGrassFireState::Extinguished;
        }
        else
        {
            const float BurnSeconds = static_cast<float>( FMath::Max( 0.0, Now - FMath::Max( PreviousTick, State.IgnitedAt ) ) );
            const float FuelFraction = FMath::Max( 1.0f - PreviousProgress - State.FuelFractionPerSecond * BurnSeconds, 0.0f );
            State.BurnProgress = 1.0f - FuelFraction;
            if( MapCell->Fuel * FuelFraction <= MinimumFuel )
            {
                State.FireState = State.IgnitionType == ERTPSGrassType::Dry
                    ? ERTPSGrassFireState::Consumed : ERTPSGrassFireState::Burned;
                State.BurnProgress = 1.0f;
            }
        }

        GrassState.SetCell( Coordinates, State );
        ApplyUpdate( Coordinates, State, PreviousProgress );
        if( State.FireState != ERTPSGrassFireState::Burning )
        {
            It.RemoveCurrent();
            continue;
        }

        CollectSpreadTargets( Coordinates, State, Now, ClampedWind, SpreadTargets );
    }

    // Starting fires after the active sweep keeps them out of this tick's propagation.
    for( const TPair<FIntPoint, FIntPoint>& Spread : SpreadTargets )
    {
        const FRTPSGrassStateCell* State = GrassState.FindCell( Spread.Key );
        if( !IsBurning( Spread.Key ) && !( State && State->IsBurnt() ) )
        {
            PrepareNeighborhood( Spread.Key );
            TryIgniteCell( Spread.Key, Now, FRTPSGrassGrid::CellToWorldCenter( Spread.Key ), Spread.Value );
        }
    }
}

#pragma endregion

#pragma region Extinguish

bool FRTPSGrassFire::TryExtinguishCell( const FIntPoint& Coordinates )
{
    const FRTPSGrassStateCell* Existing = GrassState.FindCell( Coordinates );

    if( !Existing || Existing->FireState != ERTPSGrassFireState::Burning )
    {
        BurningCells.Remove( Coordinates );
        return false;
    }

    FRTPSGrassStateCell State = *Existing;

    State.FireState = ERTPSGrassFireState::Extinguished;

    GrassState.SetCell( Coordinates, State );
    BurningCells.Remove( Coordinates );

    return true;
}

void FRTPSGrassFire::ExtinguishAll()
{
    for( const FIntPoint& Coordinates : BurningCells )
    {
        const FRTPSGrassStateCell* Existing = GrassState.FindCell( Coordinates );

        if( !Existing || Existing->FireState != ERTPSGrassFireState::Burning )
        {
            continue;
        }

        FRTPSGrassStateCell State = *Existing;

        State.FireState = ERTPSGrassFireState::Extinguished;

        GrassState.SetCell( Coordinates, State );
    }

    BurningCells.Reset();
}

#pragma endregion

#pragma region Query

bool FRTPSGrassFire::IsBurning( const FIntPoint& Coordinates ) const
{
    return BurningCells.Contains( Coordinates );
}

bool FRTPSGrassFire::HasBurningCells() const
{
    return !BurningCells.IsEmpty();
}

const TSet<FIntPoint>& FRTPSGrassFire::GetBurningCells() const
{
    return BurningCells;
}

float FRTPSGrassFire::GetBurnProgress( const FIntPoint& Coordinates ) const
{
    const FRTPSGrassStateCell* StateCell = GrassState.FindCell( Coordinates );

    if( !StateCell )
    {
        return 0.0f;
    }

    return FMath::Clamp(
        StateCell->BurnProgress,
        0.0f,
        1.0f
    );
}

#pragma endregion

#pragma region Fire Propagation

void FRTPSGrassFire::CollectSpreadTargets(
    const FIntPoint& Coordinates,
    const FRTPSGrassStateCell& State,
    double Now,
    const FVector2D& Wind,
    TMap<FIntPoint, FIntPoint>& OutTargets ) const
{
    if( State.IgnitionType != ERTPSGrassType::Dry ||
        ( State.SpreadFrom.IsSet() && IsBurning( State.SpreadFrom.GetValue() ) ) )
    {
        return;
    }

    for( const FIntPoint& Offset : FRTPSGrassGrid::CardinalNeighbors )
    {
        const double Alignment = FMath::Clamp( Wind.X * Offset.X + Wind.Y * Offset.Y, -1.0, 1.0 );
        const double SpreadDelay = SpreadDelaySeconds - WindDelaySeconds * Alignment;
        if( Now - State.IgnitedAt >= SpreadDelay )
        {
            const FIntPoint Target = Coordinates + Offset;
            const FIntPoint* Parent = OutTargets.Find( Target );
            if( !Parent || State.IgnitedAt < GrassState.FindCell( *Parent )->IgnitedAt )
            {
                OutTargets.Add( Target, Coordinates );
            }
        }
    }
}

#pragma endregion

#pragma region Scorch

void FRTPSGrassFire::ScorchNeighbors( const FIntPoint& Coordinates )
{
    for( const FIntPoint& Offset : FRTPSGrassGrid::CardinalNeighbors )
    {
        ScorchCell( Coordinates + Offset, NeighborScorchAmount );
    }
}

void FRTPSGrassFire::ScorchCell( const FIntPoint& Coordinates, float Amount )
{
    const FRTPSGrassMapCell* MapCell = GrassMap.FindCell( Coordinates );

    if( !MapCell || MapCell->Type == ERTPSGrassType::None )
    {
        return;
    }

    FRTPSGrassStateCell State;

    if( const FRTPSGrassStateCell* Existing = GrassState.FindCell( Coordinates ) )
    {
        State = *Existing;
    }

    if( State.FireState == ERTPSGrassFireState::Consumed )
    {
        return;
    }

    Amount = FMath::Clamp( Amount, 0.0f, 1.0f );

    if( State.ScorchAmount >= Amount )      // 더 강한 그을림만 반영
    {
        return;
    }

    State.ScorchAmount = Amount;

    GrassState.SetCell( Coordinates, State );
}

#pragma endregion