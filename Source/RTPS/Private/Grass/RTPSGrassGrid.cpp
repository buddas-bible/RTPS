#include "Grass/RTPSGrassGrid.h"

#pragma region World Coordinates

FIntPoint FRTPSGrassGrid::WorldToCell( const FVector2D& Location )
{
    return FIntPoint(
        FMath::FloorToInt32( Location.X / CellSizeCm ),
        FMath::FloorToInt32( Location.Y / CellSizeCm )
    );
}

FIntPoint FRTPSGrassGrid::WorldToChunk( const FVector2D& Location )
{
    return CellToChunk( WorldToCell( Location ) );
}

#pragma endregion

#pragma region Grid Coordinates

FIntPoint FRTPSGrassGrid::CellToChunk( const FIntPoint& Cell )
{
    return FIntPoint(
        FloorDivide( Cell.X, ChunkResolution ),
        FloorDivide( Cell.Y, ChunkResolution )
    );
}

FIntPoint FRTPSGrassGrid::CellToLocal( const FIntPoint& Cell )
{
    const FIntPoint Chunk = CellToChunk( Cell );

    return Cell - Chunk * ChunkResolution;
}

int32 FRTPSGrassGrid::LocalToIndex( const FIntPoint& Local )
{
    check( Local.X >= 0 && Local.X < ChunkResolution );
    check( Local.Y >= 0 && Local.Y < ChunkResolution );

    return Local.Y * ChunkResolution + Local.X;
}

FIntPoint FRTPSGrassGrid::IndexToLocal( int32 Index )
{
    check( Index >= 0 && Index < CellsPerChunk );

    return FIntPoint(
        Index % ChunkResolution,
        Index / ChunkResolution
    );
}

#pragma endregion

#pragma region World Position

FVector2D FRTPSGrassGrid::CellToWorldOrigin( const FIntPoint& Cell )
{
    return FVector2D(
        static_cast< double >( Cell.X ) * CellSizeCm,
        static_cast< double >( Cell.Y ) * CellSizeCm
    );
}

FVector2D FRTPSGrassGrid::CellToWorldCenter( const FIntPoint& Cell )
{
    constexpr double HalfCellSize = CellSizeCm * 0.5;

    return CellToWorldOrigin( Cell ) +
        FVector2D( HalfCellSize, HalfCellSize );
}

FVector2D FRTPSGrassGrid::ChunkToWorldOrigin( const FIntPoint& Chunk )
{
    return FVector2D(
        static_cast< double >( Chunk.X ) * ChunkSizeCm,
        static_cast< double >( Chunk.Y ) * ChunkSizeCm
    );
}

#pragma endregion

#pragma region Utilities

int32 FRTPSGrassGrid::FloorDivide( int32 Value, int32 Divisor )
{
    check( Divisor > 0 );

    const int32 Quotient = Value / Divisor;
    const int32 Remainder = Value % Divisor;

    return Quotient - ( Remainder < 0 ? 1 : 0 );
}

#pragma endregion