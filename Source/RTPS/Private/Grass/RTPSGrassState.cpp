#include "Grass/RTPSGrassState.h"

#pragma region Cell Access

const FRTPSGrassStateCell* FRTPSGrassState::FindCell( const FIntPoint& Coordinates ) const
{
    const FIntPoint ChunkCoordinates = FRTPSGrassGrid::CellToChunk( Coordinates );

    const FChunk* Chunk = Chunks.Find( ChunkCoordinates );

    if( !Chunk )
    {
        return nullptr;
    }

    const FIntPoint Local = FRTPSGrassGrid::CellToLocal( Coordinates );

    const int32 Index = FRTPSGrassGrid::LocalToIndex( Local );

    return Chunk->Cells.Find( Index );
}

void FRTPSGrassState::SetCell( const FIntPoint& Coordinates, const FRTPSGrassStateCell& Cell )
{
    const FIntPoint ChunkCoordinates = FRTPSGrassGrid::CellToChunk( Coordinates );

    const FIntPoint Local = FRTPSGrassGrid::CellToLocal( Coordinates );

    const int32 Index = FRTPSGrassGrid::LocalToIndex( Local );

    FChunk& Chunk = Chunks.FindOrAdd( ChunkCoordinates );

    if( FRTPSGrassStateCell* Existing = Chunk.Cells.Find( Index ) )
    {
        if( bTrackDirtyCells && ( Existing->FireState != Cell.FireState ||
            Existing->BurnProgress != Cell.BurnProgress || Existing->ScorchAmount != Cell.ScorchAmount ) )
        {
            DirtyCells.Add( Coordinates );
        }
        *Existing = Cell;
        return;
    }

    Chunk.Cells.Add( Index, Cell );
    if( bTrackDirtyCells )
    {
        DirtyCells.Add( Coordinates );
    }
}

void FRTPSGrassState::RemoveCell( const FIntPoint& Coordinates )
{
    const FIntPoint ChunkCoordinates = FRTPSGrassGrid::CellToChunk( Coordinates );

    FChunk* Chunk = Chunks.Find( ChunkCoordinates );

    if( !Chunk )
    {
        return;
    }

    const FIntPoint Local = FRTPSGrassGrid::CellToLocal( Coordinates );

    const int32 Index = FRTPSGrassGrid::LocalToIndex( Local );

    if( Chunk->Cells.Remove( Index ) > 0 && bTrackDirtyCells )
    {
        DirtyCells.Add( Coordinates );
    }

    if( Chunk->Cells.IsEmpty() )
    {
        Chunks.Remove( ChunkCoordinates );
    }
}

#pragma endregion

#pragma region Chunk Management

bool FRTPSGrassState::HasChunk( const FIntPoint& Coordinates ) const
{
    return Chunks.Contains( Coordinates );
}

void FRTPSGrassState::RemoveChunk( const FIntPoint& Coordinates )
{
    if( bTrackDirtyCells )
    {
        if( const FChunk* Chunk = Chunks.Find( Coordinates ) )
        {
            const FIntPoint Origin = Coordinates * FRTPSGrassGrid::ChunkResolution;
            for( const auto& Pair : Chunk->Cells )
            {
                DirtyCells.Add( Origin + FRTPSGrassGrid::IndexToLocal( Pair.Key ) );
            }
        }
    }

    Chunks.Remove( Coordinates );
}

void FRTPSGrassState::Reset()
{
    if( bTrackDirtyCells )
    {
        for( const auto& ChunkPair : Chunks )
        {
            const FIntPoint Origin = ChunkPair.Key * FRTPSGrassGrid::ChunkResolution;
            for( const auto& CellPair : ChunkPair.Value.Cells )
            {
                DirtyCells.Add( Origin + FRTPSGrassGrid::IndexToLocal( CellPair.Key ) );
            }
        }
    }

    Chunks.Reset();
}

#pragma endregion

#pragma region Dirty Cells

void FRTPSGrassState::ConsumeDirtyCells( TSet<FIntPoint>& OutDirtyCells )
{
    Swap( OutDirtyCells, DirtyCells );

    DirtyCells.Reset();
}

#pragma endregion
