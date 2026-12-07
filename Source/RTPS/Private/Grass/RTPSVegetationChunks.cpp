#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "UObject/UObjectIterator.h"

namespace
{
constexpr double VegetationChunkSizeCm = 1600.0;

FIntVector GrassRootKey(FVector Root)
{
	// PCG reproduces a root from its seed. A 1 mm key tolerates transform round-trips.
	return FIntVector(FMath::RoundToInt(Root.X * 10.0), FMath::RoundToInt(Root.Y * 10.0),
		FMath::RoundToInt(Root.Z * 10.0));
}
}

FIntPoint URTPSVegetationGridSubsystem::ChunkCoordinates(FVector2D Location)
{
	return FIntPoint(FMath::FloorToInt(Location.X / VegetationChunkSizeCm),
		FMath::FloorToInt(Location.Y / VegetationChunkSizeCm));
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
	if (CutChunks.IsEmpty() && FireStates.IsEmpty())
	{
		return;
	}
	PendingRestore.Add(Component);
	if (!RestoreTimer.IsValid())
	{
		RestoreTimer = GetWorld()->GetTimerManager().SetTimerForNextTick(
			this, &URTPSVegetationGridSubsystem::RestoreGeneratedGrass);
	}
}

void URTPSVegetationGridSubsystem::OnLevelAdded(ULevel* Level, UWorld* World)
{
	if (!Level || World != GetWorld())
	{
		return;
	}
	bSpatialIndexDirty = true;
	InvalidateDistribution();
	if (CutChunks.IsEmpty() && FireStates.IsEmpty())
	{
		return;
	}
	for (AActor* Actor : Level->Actors)
	{
		if (!IsValid(Actor))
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

void URTPSVegetationGridSubsystem::OnLevelRemoved(ULevel*, UWorld* World)
{
	if (World == GetWorld())
	{
		bSpatialIndexDirty = true;
		InvalidateDistribution();
	}
}

void URTPSVegetationGridSubsystem::RestoreGeneratedGrass()
{
	RestoreTimer.Invalidate();
	auto Entries = MoveTemp(PendingRestore);
	PendingRestore.Reset();
	auto* Stumps = GetWorld()->GetSubsystem<URTPSGrassStumpSubsystem>();
	for (const auto& Entry : Entries)
	{
		UInstancedStaticMeshComponent* Component = Entry.Get();
		if (!Component || !Component->IsRegistered())
		{
			continue;
		}
		bool bChanged = false;
		TArray<int32> Consumed;
		for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
		{
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, true))
			{
				continue;
			}
			const FVector Root = Transform.GetLocation();
			const FCellFire* Fire = FireStates.Find(CellCoordinates(Root));
			if (Fire && Fire->bBurnt && Fire->bConsumesGrass)
			{
				Consumed.Add(Index);
				continue;
			}
			const auto* Chunk = CutChunks.Find(ChunkCoordinates(FVector2D(Root)));
			if (const FCutRoot* Cut = Chunk ? Chunk->Find(GrassRootKey(Root)) : nullptr;
				Cut && !Stumps->Contains(Component, Index))
			{
				Stumps->Track(Component, Index, Cut->RemainingFraction, Cut->CutTime);
			}
			if (Fire && Fire->bBurnt)
			{
				MarkBurntInstance(*Component, Index);
				bChanged = true;
			}
		}
		if (!Consumed.IsEmpty())
		{
			Stumps->RemoveGrassInstances(*Component, Consumed);
		}
		if (bChanged)
		{
			Component->MarkRenderStateDirty();
		}
	}
	InvalidateDistribution();
}
