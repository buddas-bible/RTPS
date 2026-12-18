#pragma once

#include "CoreMinimal.h"

class FRTPSGrassGrid
{
public:
#pragma region Constants

    static constexpr int32 CellSizeCm = 100;
    static constexpr int32 ChunkResolution = 16;
    static constexpr int32 ChunkSizeCm = CellSizeCm * ChunkResolution;
    static constexpr int32 CellsPerChunk = ChunkResolution * ChunkResolution;
    static inline const FIntPoint CardinalNeighbors[] = {
        FIntPoint( 1, 0 ), FIntPoint( -1, 0 ), FIntPoint( 0, 1 ), FIntPoint( 0, -1 )
    };

#pragma endregion

public:
#pragma region World Coordinates

    static FIntPoint WorldToCell( const FVector2D& Location );
    static FIntPoint WorldToChunk( const FVector2D& Location );

#pragma endregion

#pragma region Grid Coordinates

    static FIntPoint CellToChunk( const FIntPoint& Cell );
    static FIntPoint CellToLocal( const FIntPoint& Cell );

    static int32 LocalToIndex( const FIntPoint& Local );
    static FIntPoint IndexToLocal( int32 Index );

#pragma endregion

#pragma region World Position

    static FVector2D CellToWorldOrigin( const FIntPoint& Cell );
    static FVector2D CellToWorldCenter( const FIntPoint& Cell );
    static FVector2D ChunkToWorldOrigin( const FIntPoint& Chunk );

#pragma endregion

private:
#pragma region Utilities

    static int32 FloorDivide( int32 Value, int32 Divisor );

#pragma endregion
};
