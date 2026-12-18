#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"

class FRTPSGrassMap;
class FRTPSGrassState;
struct FRTPSGrassStateCell;

class FRTPSGrassFire
{
public:
#pragma region Constructor

    FRTPSGrassFire( const FRTPSGrassMap& InGrassMap, FRTPSGrassState& InGrassState );

#pragma endregion

private:
#pragma region Constants

    static constexpr float BurnDurationSeconds = 4.0f;
    static constexpr float SpreadDelaySeconds = 2.75f;
    static constexpr float WindDelaySeconds = 0.5f;

    static constexpr float NeighborScorchAmount = 0.5f;

#pragma endregion

public:
#pragma region Ignition

    static constexpr float MinimumFuel = 0.0001f;

    int32 IgniteSphere( const FVector& Origin, double Radius );
    bool TryIgniteCell( const FIntPoint& Coordinates );
    bool TryIgniteCell( const FIntPoint& Coordinates, double Now, const FVector2D& IgnitionXY,
        TOptional<FIntPoint> SpreadFrom = {} );

#pragma endregion

public:
#pragma region Combustion

    void Update( float DeltaSeconds, const FVector2D& Wind );
    void UpdateTo( double Now, const FVector2D& Wind,
        TFunctionRef<void( const FIntPoint& )> PrepareNeighborhood,
        TFunctionRef<void( const FIntPoint&, const FRTPSGrassStateCell&, float )> ApplyUpdate );

#pragma endregion

public:
#pragma region Extinguish

    bool TryExtinguishCell( const FIntPoint& Coordinates );
    void ExtinguishAll();

#pragma endregion

public:
#pragma region Query

    bool IsBurning( const FIntPoint& Coordinates ) const;
    bool HasBurningCells() const;
    const TSet<FIntPoint>& GetBurningCells() const;
    float GetBurnProgress( const FIntPoint& Coordinates ) const;

#pragma endregion

private:
#pragma region Fire Propagation

    void CollectSpreadTargets(
        const FIntPoint& Coordinates,
        const FRTPSGrassStateCell& State,
        double Now,
        const FVector2D& Wind,
        TMap<FIntPoint, FIntPoint>& OutTargets ) const;

#pragma endregion

private:
#pragma region Scorch

    void ScorchNeighbors( const FIntPoint& Coordinates );
    void ScorchCell( const FIntPoint& Coordinates, float Amount );

#pragma endregion

private:
#pragma region Data

    const FRTPSGrassMap& GrassMap;
    FRTPSGrassState& GrassState;

    TSet<FIntPoint> BurningCells;
    double LastUpdateTime = 0.0;

#pragma endregion
};
