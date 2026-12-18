#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "Containers/StaticArray.h"
#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSGrassTypes.h"

struct FRTPSGrassMapCell
{
    ERTPSGrassType Type = ERTPSGrassType::None;
    double GroundZ = 0.0;
    float Fuel = 1.0f;
    ERTPSGrassDataSource Source = ERTPSGrassDataSource::Distribution;
};

class FRTPSGrassMap
{
private:
#pragma region Internal Types

    struct FChunk
    {
        TStaticArray<FRTPSGrassMapCell, FRTPSGrassGrid::CellsPerChunk> Cells{};
        TBitArray<> RegisteredCells{ false, FRTPSGrassGrid::CellsPerChunk };
    };

#pragma endregion

public:
#pragma region Cell Access

    const FRTPSGrassMapCell* FindCell( const FIntPoint& Coordinates ) const;

    void SetCell( const FIntPoint& Coordinates, const FRTPSGrassMapCell& Cell );
    void RemoveCell( const FIntPoint& Coordinates );

#pragma endregion

public:
#pragma region Chunk Management

    bool HasChunk( const FIntPoint& Coordinates ) const;
    void RemoveChunk( const FIntPoint& Coordinates );
    void Reset();

#pragma endregion

private:
#pragma region Data

    TMap<FIntPoint, FChunk> Chunks;

#pragma endregion
};
