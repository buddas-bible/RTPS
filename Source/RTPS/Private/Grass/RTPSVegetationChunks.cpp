#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Grass/RTPSGrassLandscapeData.h"
#include "Grass/RTPSGrassRendering.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "PCGComponent.h"
#include "UObject/UObjectIterator.h"

namespace
{

FIntVector GrassRootKey(FVector Root)
{
	// PCG reproduces a root from its seed. A 1 mm key tolerates transform round-trips.
	return FIntVector(FMath::RoundToInt(Root.X * 10.0), FMath::RoundToInt(Root.Y * 10.0),
		FMath::RoundToInt(Root.Z * 10.0));
}

bool IsPCGUpdatingGrass(AActor& Owner)
{
	for (const UPCGComponent* PCG : TInlineComponentArray<UPCGComponent*>(&Owner))
	{
		if (PCG->IsGenerating() || PCG->IsCleaningUp())
		{
			return true;
		}
	}
	return false;
}

}

FIntPoint URTPSVegetationGridSubsystem::ChunkCoordinates(FVector2D Location)
{
	return FRTPSGrassGrid::WorldToChunk( Location );
}

TArray<UInstancedStaticMeshComponent*> URTPSVegetationGridSubsystem::QueryGrassComponents(const FBox2D& Region)
{
	if (bSpatialIndexDirty)
	{
		GrassChunks.Reset();
		for (UInstancedStaticMeshComponent* Component : TObjectRange<UInstancedStaticMeshComponent>())
		{
			if (!IsValid(Component) || Component->GetWorld() != GetWorld() || !Component->IsRegistered()
				|| !GetGrassMaterial(*Component))
			{
				continue;
			}
			BindFireState(*Component);
			const FBox Bounds = Component->Bounds.GetBox().ExpandBy(1.0);
			const FIntPoint First = ChunkCoordinates(FVector2D(Bounds.Min));
			const FIntPoint Last = ChunkCoordinates(FVector2D(Bounds.Max));
			for (int32 Y = First.Y; Y <= Last.Y; ++Y)
			{
				for (int32 X = First.X; X <= Last.X; ++X)
				{
					GrassChunks.FindOrAdd(FIntPoint(X, Y)).Add(Component);
				}
			}
		}
		bSpatialIndexDirty = false;
	}

	TArray<UInstancedStaticMeshComponent*> Result;
	TSet<UInstancedStaticMeshComponent*> Seen;
	const FIntPoint First = ChunkCoordinates(Region.Min);
	const FIntPoint Last = ChunkCoordinates(Region.Max);
	for (int32 Y = First.Y; Y <= Last.Y; ++Y)
	{
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			const auto* Chunk = GrassChunks.Find(FIntPoint(X, Y));
			if (!Chunk)
			{
				continue;
			}
			for (const auto& Entry : *Chunk)
			{
				if (UInstancedStaticMeshComponent* Component = Entry.Get())
				{
					const FBox Bounds = Component->Bounds.GetBox().ExpandBy(1.0);
					if (Component->IsRegistered() && Region.Intersect(FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max)))
						&& !Seen.Contains(Component))
					{
						Seen.Add(Component);
						Result.Add(Component);
					}
				}
			}
		}
	}
	return Result;
}

void URTPSVegetationGridSubsystem::RememberCut(FVector Root, float RemainingFraction)
{
	CutChunks.FindOrAdd(ChunkCoordinates(FVector2D(Root))).FindOrAdd(GrassRootKey(Root),
		FCutRoot{GetWorld()->GetTimeSeconds(), RemainingFraction});
}

void URTPSVegetationGridSubsystem::QueueGrassRestore(UInstancedStaticMeshComponent* Component)
{
	if (CutChunks.IsEmpty() && !GrassState.HasCells())
	{
		return;
	}
	PendingRestore.Add(Component);
	ScheduleGrassRestore();
}

void URTPSVegetationGridSubsystem::ScheduleGrassRestore()
{
	if (!PendingRestore.IsEmpty() && !RestoreTimer.IsValid())
	{
		RestoreTimer = GetWorld()->GetTimerManager().SetTimerForNextTick(
			this, &URTPSVegetationGridSubsystem::RestoreGeneratedGrass);
	}
}

bool URTPSVegetationGridSubsystem::IsGrassRestorePending(const FIntPoint& Coordinates) const
{
	if (PendingRestore.IsEmpty())
	{
		return false;
	}
	const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin(Coordinates);
	const FBox2D Region(Min, Min + FVector2D(FRTPSGrassGrid::CellSizeCm));
	for (const auto& Entry : PendingRestore)
	{
		const UInstancedStaticMeshComponent* Component = Entry.Get();
		if (Component && Component->IsRegistered())
		{
			const FBox Bounds = Component->Bounds.GetBox().ExpandBy(1.0);
			if (Region.Intersect(FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max))))
			{
				return true;
			}
		}
	}
	return false;
}

void URTPSVegetationGridSubsystem::OnLevelAdded(ULevel* Level, UWorld* World)
{
	if (!Level || World != GetWorld())
	{
		return;
	}
	bSpatialIndexDirty = true;
	BindGroundMaps(Level);
	InvalidateDistribution();
	for (AActor* Actor : Level->Actors)
	{
		if (auto* Data = Cast<ARTPSGrassLandscapeData>(Actor); IsValid(Data))
		{
			AddLandscapeGrassData(*Data);
		}
	}
	const bool bRestoreExistingState = !CutChunks.IsEmpty() || GrassState.HasCells();
	for (AActor* Actor : Level->Actors)
	{
		if (!IsValid(Actor))
		{
			continue;
		}
		for (UPCGComponent* PCG : TInlineComponentArray<UPCGComponent*>(Actor))
		{
			TrackPCGGrassSource(*PCG);
		}
		if (!bRestoreExistingState)
		{
			continue;
		}
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Actor);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			if (GetGrassMaterial(*Component))
			{
				QueueGrassRestore(Component);
			}
		}
	}
}

void URTPSVegetationGridSubsystem::OnLevelRemoved(ULevel* Level, UWorld* World)
{
	if (World == GetWorld())
	{
		bSpatialIndexDirty = true;
		InvalidateDistribution();
		TArray<UPCGComponent*> UnloadedSources;
		for (const auto& Entry : PCGGrassSources)
		{
			if (UPCGComponent* PCG = Entry.Key.Get(); PCG && PCG->GetComponentLevel() == Level)
			{
				UnloadedSources.Add(PCG);
			}
		}
		for (UPCGComponent* PCG : UnloadedSources)
		{
			UntrackPCGGrassSource(*PCG);
		}
	}
}

void URTPSVegetationGridSubsystem::RestoreGeneratedGrass()
{
	RestoreTimer.Invalidate();
	auto Entries = MoveTemp(PendingRestore);
	PendingRestore.Reset();
	auto* Stumps = GetWorld()->GetSubsystem<URTPSGrassStumpSubsystem>();
	const double Now = GetWorld()->GetTimeSeconds();
	bool bRestored = false;
	for (const auto& Entry : Entries)
	{
		UInstancedStaticMeshComponent* Component = Entry.Get();
		AActor* Owner = Component ? Component->GetOwner() : nullptr;
		if (!IsValid(Owner) || Component->GetWorld() != GetWorld() || !GetGrassMaterial(*Component))
		{
			continue;
		}
		if (IsPCGUpdatingGrass(*Owner))
		{
			PendingRestore.Add(Entry);
			continue;
		}
		if (!Component->IsRegistered())
		{
			continue;
		}
		BindFireState(*Component);
		bRestored = true;
		bool bStumpsScaled = false;
		TMap<int32, FRTPSGrassRenderCell> Updates;
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, true))
			{
				continue;
			}
			const FVector Root = Transform.GetLocation();
			const TOptional<FRTPSGrassRenderCell> Update = FRTPSGrassRendering::ResolveFinalizedCell(
				GrassState.FindCell(CellCoordinates(Root)));
			if (Update && Update->bConsumed)
			{
				Updates.Add(Index, Update.GetValue());
				continue;
			}
			const auto* Chunk = CutChunks.Find(ChunkCoordinates(FVector2D(Root)));
			if (const FCutRoot* Cut = Chunk ? Chunk->Find(GrassRootKey(Root)) : nullptr)
			{
				const double FadeAlpha = URTPSGrassStumpSubsystem::GetFadeAlpha(Cut->CutTime, Now);
				if (FadeAlpha >= 1.0)
				{
					// Expired and fire-consumed roots use the same stump-aware removal batch.
					Updates.Add(Index, FRTPSGrassRenderCell{0.0f, true});
					continue;
				}
				if (!Stumps->Contains(Component, Index))
				{
					bStumpsScaled |= Stumps->Track(Component, Index, Cut->RemainingFraction, Cut->CutTime, FadeAlpha);
				}
			}
			if (Update)
			{
				Updates.Add(Index, Update.GetValue());
			}
		}
		ApplyGrassInstanceUpdates(*Component, Updates);
		if (bStumpsScaled)
		{
			Component->MarkRenderStateDirty();
		}
	}
	if (bRestored)
	{
		InvalidateDistribution();
	}
	ScheduleGrassRestore();
}
