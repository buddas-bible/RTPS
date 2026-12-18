#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"
#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSGrassTypes.h"

struct FRTPSGrassStateCell
{
    ERTPSGrassFireState FireState = ERTPSGrassFireState::Unburned;

    float BurnProgress = 0.0f;
    float ScorchAmount = 0.0f;
    ERTPSGrassType IgnitionType = ERTPSGrassType::None;
    double IgnitedAt = 0.0;
    FVector2D IgnitionXY = FVector2D::ZeroVector;
    TOptional<FIntPoint> SpreadFrom;
    float FuelFractionPerSecond = 0.0f;

    bool IsBurnt() const
    {
        return FireState == ERTPSGrassFireState::Burned || FireState == ERTPSGrassFireState::Consumed;
    }
};

class FRTPSGrassState
{
private:
#pragma region Internal Types

    struct FChunk
    {
        TMap<int32, FRTPSGrassStateCell> Cells;
    };

#pragma endregion

public:
    explicit FRTPSGrassState( bool bInTrackDirtyCells = true )
        : bTrackDirtyCells( bInTrackDirtyCells )
    {
    }

#pragma region Cell Access

    const FRTPSGrassStateCell* FindCell( const FIntPoint& Coordinates ) const;

    void SetCell( const FIntPoint& Coordinates, const FRTPSGrassStateCell& Cell );

    void RemoveCell( const FIntPoint& Coordinates );

#pragma endregion

public:
#pragma region Chunk Management

    bool HasChunk( const FIntPoint& Coordinates ) const;
    bool HasCells() const { return !Chunks.IsEmpty(); }
    void RemoveChunk( const FIntPoint& Coordinates );
    void Reset();

#pragma endregion

public:
#pragma region Dirty Cells

    void ConsumeDirtyCells( TSet<FIntPoint>& OutDirtyCells );

#pragma endregion

private:
#pragma region Data

    TMap<FIntPoint, FChunk> Chunks;
    TSet<FIntPoint> DirtyCells;
    bool bTrackDirtyCells;

#pragma endregion
};
