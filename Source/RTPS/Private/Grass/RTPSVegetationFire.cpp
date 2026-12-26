#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Grass/RTPSGrassRendering.h"
#include "Grass/RTPSGrassStumpSubsystem.h"

namespace
{

constexpr float VegetationFireUpdateSeconds = 0.25f;	// 화재 업데이트 주기 (초 단위)

}

void URTPSVegetationGridSubsystem::PopulateGrassMapNeighborhood(
	const FIntPoint& Coordinates, float DefaultMoisture, bool bPCGExecuting)
{
	PopulateGrassMapCell(Coordinates, DefaultMoisture, bPCGExecuting);
	for (const FIntPoint& Offset : FRTPSGrassGrid::CardinalNeighbors)
	{
		PopulateGrassMapCell(Coordinates + Offset, DefaultMoisture, bPCGExecuting);
	}
}

bool URTPSVegetationGridSubsystem::IsBurnt(FVector WorldLocation) const
{
	const FRTPSGrassStateCell* State = GrassState.FindCell(CellCoordinates(WorldLocation));
	return State && State->IsBurnt();
}

bool URTPSVegetationGridSubsystem::IsBurningAtSurface(FVector Surface, double HeightTolerance)
{
	const FIntPoint Cell = CellCoordinates(Surface);
	if (!GrassFire.IsBurning(Cell)) return false;
	const auto* Map = GrassMap.FindCell(Cell);
	if (!Map || Map->Type == ERTPSGrassType::None || FMath::Abs(Map->GroundZ - Surface.Z) > HeightTolerance)
		return false;

	// Stumps can disappear between simulation updates. Read the current distribution.
	const auto& Live = GetCachedGrassDistribution(Cell);
	return Live.Fuel * (1.f - GrassFire.GetBurnProgress(Cell)) > FRTPSGrassFire::MinimumFuel;
}

bool URTPSVegetationGridSubsystem::TryIgniteCell(FVector WorldLocation)
{
	const FIntPoint Coordinates = CellCoordinates(WorldLocation);
	if (GrassFire.IsBurning(Coordinates) || IsBurnt(WorldLocation))
	{
		return false;
	}

	PopulateGrassMapNeighborhood(Coordinates, GetDefaultGrassMoisture(), IsPCGExecuting());
	if (!GrassFire.TryIgniteCell(Coordinates, GetWorld()->GetTimeSeconds(), FVector2D(WorldLocation)))
	{
		return false;
	}

	FTimerManager& Timers = GetWorld()->GetTimerManager();
	if (!Timers.IsTimerActive(FireTimer))
	{
		Timers.SetTimer(FireTimer, this, &URTPSVegetationGridSubsystem::UpdateFire, VegetationFireUpdateSeconds, true);
	}
	return true;
}

void URTPSVegetationGridSubsystem::UpdateFire()
{
	const float DefaultMoisture = GetDefaultGrassMoisture();
	const bool bPCGExecuting = IsPCGExecuting();
	const FVector WorldWind = GetFireWind();
	GrassFire.UpdateTo(GetWorld()->GetTimeSeconds(), FVector2D(WorldWind),
		[this, DefaultMoisture, bPCGExecuting](const FIntPoint& Coordinates)
		{
			PopulateGrassMapNeighborhood(Coordinates, DefaultMoisture, bPCGExecuting);
		},
		[this](const FIntPoint& Coordinates, const FRTPSGrassStateCell& State, float PreviousProgress)
		{
			if (State.BurnProgress > PreviousProgress)
			{
				StampBurntGround(GetBurntGroundStampLocation(Coordinates), State, PreviousProgress);
			}
			if (State.IsBurnt())
			{
				ApplyBurntAppearance(Coordinates, State);
			}
		});
	UpdateBurntGroundMasks();
	UpdateVisibleFireEffects(WorldWind);
	if (!GrassFire.HasBurningCells())
	{
		GetWorld()->GetTimerManager().ClearTimer(FireTimer);
	}
}

void URTPSVegetationGridSubsystem::ApplyBurntAppearance(FIntPoint Coordinates, const FRTPSGrassStateCell& State)
{
	const TOptional<FRTPSGrassRenderCell> Update = FRTPSGrassRendering::ResolveFinalizedCell(&State);
	if (!Update)
	{
		return;
	}

	if (WriteFireState(Coordinates, Update->bConsumed))
    {
        if (Update->bConsumed) QueueConsumed(Coordinates);
        return;
    }

    UWorld* World = GetWorld();
    const FVector2D Min = FRTPSGrassGrid::CellToWorldOrigin( Coordinates );
	const FVector2D Max = Min + FVector2D( FRTPSGrassGrid::CellSizeCm );

	for (UInstancedStaticMeshComponent* Component : QueryGrassComponents(FBox2D(Min, Max)))
	{
		if (!IsValid(Component) || Component->GetWorld() != World || !Component->IsRegistered()
			|| !GetGrassMaterial(*Component))
		{
			continue;
		}

		const FBox Bounds = Component->Bounds.GetBox().ExpandBy(1.0);
		const FBox Region(FVector(Min.X, Min.Y, Bounds.Min.Z), FVector(Max.X, Max.Y, Bounds.Max.Z));
		if (!Bounds.Intersect(Region))
		{
			continue;
		}

		TMap<int32, FRTPSGrassRenderCell> Updates;
		for (const int32 Index : Component->GetInstancesOverlappingBox(Region, true))
		{
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, true) || CellCoordinates(Transform.GetLocation()) != Coordinates)
			{
				continue;
			}

			Updates.Add(Index, Update.GetValue());
		}
		ApplyGrassInstanceUpdates(*Component, Updates);
	}
}

void URTPSVegetationGridSubsystem::ApplyGrassInstanceUpdates(
	UInstancedStaticMeshComponent& Component, const TMap<int32, FRTPSGrassRenderCell>& Updates)
{
	if (Updates.IsEmpty())
	{
		return;
	}
	URTPSGrassStumpSubsystem* Stumps = GetWorld()->GetSubsystem<URTPSGrassStumpSubsystem>();
	const bool bApplied = FRTPSGrassRendering::ApplyFinalizedInstances(Component, Updates,
		[&Component, Stumps](TArray<int32>& Consumed)
		{
			const int32 ExpectedCount = Component.GetInstanceCount() - Consumed.Num();
			Stumps->RemoveGrassInstances(Component, Consumed);
			return Component.GetInstanceCount() == ExpectedCount;
		});
	UE_CLOG(!bApplied, LogTemp, Warning, TEXT("Could not apply finalized grass appearance to %s"), *Component.GetPathName());
}
