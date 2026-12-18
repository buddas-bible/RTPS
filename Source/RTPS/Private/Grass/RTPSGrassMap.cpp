#include "Grass/RTPSGrassMap.h"

#pragma region Cell Access

const FRTPSGrassMapCell* FRTPSGrassMap::FindCell(
    const FIntPoint& Coordinates ) const
{
    const FIntPoint ChunkCoordinates =
        FRTPSGrassGrid::CellToChunk( Coordinates );

    const FChunk* Chunk = Chunks.Find( ChunkCoordinates );

    if( !Chunk )
    {
        return nullptr;
    }

    const FIntPoint Local =
        FRTPSGrassGrid::CellToLocal( Coordinates );

    const int32 Index =
        FRTPSGrassGrid::LocalToIndex( Local );

    return Chunk->RegisteredCells[Index] ? &Chunk->Cells[Index] : nullptr;
}

void FRTPSGrassMap::SetCell(
    const FIntPoint& Coordinates,
    const FRTPSGrassMapCell& Cell )
{
    const FIntPoint ChunkCoordinates =
        FRTPSGrassGrid::CellToChunk( Coordinates );

    const FIntPoint Local =
        FRTPSGrassGrid::CellToLocal( Coordinates );

    const int32 Index =
        FRTPSGrassGrid::LocalToIndex( Local );

    FChunk& Chunk = Chunks.FindOrAdd( ChunkCoordinates );

    Chunk.Cells[Index] = Cell;
    Chunk.RegisteredCells[Index] = true;
}

void FRTPSGrassMap::RemoveCell( const FIntPoint& Coordinates )
{
    if( FChunk* Chunk = Chunks.Find( FRTPSGrassGrid::CellToChunk( Coordinates ) ) )
    {
        const int32 Index = FRTPSGrassGrid::LocalToIndex( FRTPSGrassGrid::CellToLocal( Coordinates ) );
        Chunk->RegisteredCells[Index] = false;
    }
}

#pragma endregion

#pragma region Chunk Management

bool FRTPSGrassMap::HasChunk(
    const FIntPoint& Coordinates ) const
{
    return Chunks.Contains( Coordinates );
}

void FRTPSGrassMap::RemoveChunk(
    const FIntPoint& Coordinates )
{
    Chunks.Remove( Coordinates );
}

void FRTPSGrassMap::Reset()
{
    Chunks.Reset();
}

#pragma endregion
