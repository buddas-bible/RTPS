#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Grass/RTPSGrassStumpSubsystem.h"

namespace
{
constexpr float VegetationFireUpdateSeconds = 0.25f;
constexpr float VegetationSpreadDelaySeconds = 2.75f;
constexpr float VegetationWindDelaySeconds = 0.5f;
constexpr float VegetationBurnDurationSeconds = 4.0f;
constexpr float VegetationIgnitionMoistureLimit = 0.6f;
constexpr float VegetationMinimumFuel = 0.0001f;
constexpr int32 VegetationBurntChannel = 2;
const FIntPoint VegetationFireNeighbors[] = {
	FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)
};
}

bool URTPSVegetationGridSubsystem::IsBurnt(FVector WorldLocation) const
{
	const FCellFire* Fire = FireStates.Find(CellCoordinates(WorldLocation));
	return Fire && Fire->bBurnt;
}

bool URTPSVegetationGridSubsystem::TryIgniteCell(FVector WorldLocation)
{
	return TryIgniteCell(WorldLocation, {});
}

bool URTPSVegetationGridSubsystem::TryIgniteCell(FVector WorldLocation, TOptional<FIntPoint> SpreadFrom)
{
	if (BurningCells.Contains(CellCoordinates(WorldLocation)) || IsBurnt(WorldLocation))
	{
		return false;
	}
	const FRTPSVegetationCell Cell = GetCellAtLocation(WorldLocation);
	if (Cell.InstanceCount == 0
		|| Cell.Moisture >= VegetationIgnitionMoistureLimit || Cell.Fuel <= VegetationMinimumFuel)
	{
		return false;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	FCellFire& Fire = FireStates.FindOrAdd(Cell.Coordinates);
	Fire.FuelFractionPerSecond = Fire.FuelFraction / VegetationBurnDurationSeconds;
	Fire.IgnitedAt = Now;
	Fire.SpreadFrom = SpreadFrom;
	BurningCells.Add(Cell.Coordinates);
	FTimerManager& Timers = GetWorld()->GetTimerManager();
	if (!Timers.IsTimerActive(FireTimer))
	{
		LastFireTick = Now;
		Timers.SetTimer(FireTimer, this, &URTPSVegetationGridSubsystem::UpdateFire, VegetationFireUpdateSeconds, true);
	}
	return true;
}

void URTPSVegetationGridSubsystem::UpdateFire()
{
	const double Now = GetWorld()->GetTimeSeconds();
	const double PreviousTick = LastFireTick;
	LastFireTick = Now;
	const FVector Wind = GetFireWind().GetClampedToMaxSize(1.0);
	TMap<FIntPoint, FIntPoint> SpreadTargets;
	const auto CellCenter = [](FIntPoint Coordinates)
	{
		return FVector((Coordinates.X + 0.5) * VegetationCellSizeCm,
			(Coordinates.Y + 0.5) * VegetationCellSizeCm, 0.0);
	};

	for (auto It = BurningCells.CreateIterator(); It; ++It)
	{
		const FIntPoint Coordinates = *It;
		FCellFire& Fire = FireStates.FindChecked(Coordinates);
		const FRTPSVegetationCell Cell = GetCellAtLocation(CellCenter(Coordinates));
		if (Cell.InstanceCount == 0 || Cell.Fuel <= VegetationMinimumFuel
			|| Cell.Moisture >= VegetationIgnitionMoistureLimit)
		{
			StopFireEffect(Coordinates);
			if (Cell.InstanceCount > 0 && Cell.Fuel <= VegetationMinimumFuel)
			{
				Fire.bBurnt = true;
				ApplyBurntAppearance(Coordinates);
			}
			It.RemoveCurrent();
			continue;
		}

		const float BurnSeconds = static_cast<float>(Now - FMath::Max(PreviousTick, Fire.IgnitedAt));
		// Cutting and stump removal change the volume, but not how much of it has burned.
		const float PreviousFraction = Fire.FuelFraction;
		Fire.FuelFraction = FMath::Max(PreviousFraction - Fire.FuelFractionPerSecond * BurnSeconds, 0.0f);
		if (PreviousFraction <= 0.0f || Cell.Fuel * (Fire.FuelFraction / PreviousFraction) <= VegetationMinimumFuel)
		{
			StopFireEffect(Coordinates);
			Fire.bBurnt = true;
			ApplyBurntAppearance(Coordinates);
			It.RemoveCurrent();
			continue;
		}
		// A child may burn, but cannot start the next hop while its source is still burning.
		if (Fire.SpreadFrom.IsSet() && BurningCells.Contains(Fire.SpreadFrom.GetValue()))
		{
			continue;
		}
		for (const FIntPoint& Offset : VegetationFireNeighbors)
		{
			const double Alignment = Wind.X * Offset.X + Wind.Y * Offset.Y;
			const double SpreadDelay = VegetationSpreadDelaySeconds - VegetationWindDelaySeconds * Alignment;
			if (Now - Fire.IgnitedAt >= SpreadDelay)
			{
				const FIntPoint Target = Coordinates + Offset;
				const FIntPoint* Existing = SpreadTargets.Find(Target);
				if (!Existing || Fire.IgnitedAt < FireStates.FindChecked(*Existing).IgnitedAt)
				{
					SpreadTargets.Add(Target, Coordinates);
				}
			}
		}
	}

	// Start new fires after the current update so they cannot spread again on this tick.
	for (const TPair<FIntPoint, FIntPoint>& Spread : SpreadTargets)
	{
		TryIgniteCell(CellCenter(Spread.Key), Spread.Value);
	}
	UpdateBurntGroundMasks();
	UpdateVisibleFireEffects();
	if (BurningCells.IsEmpty())
	{
		GetWorld()->GetTimerManager().ClearTimer(FireTimer);
	}
}

void URTPSVegetationGridSubsystem::ApplyBurntAppearance(FIntPoint Coordinates)
{
	UWorld* World = GetWorld();
	auto* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();
	const FVector2D Min(Coordinates.X * VegetationCellSizeCm, Coordinates.Y * VegetationCellSizeCm);
	const FVector2D Max = Min + FVector2D(VegetationCellSizeCm, VegetationCellSizeCm);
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
		bool bChanged = false;
		for (const int32 Index : Component->GetInstancesOverlappingBox(Region, true))
		{
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, true) || CellCoordinates(Transform.GetLocation()) != Coordinates)
			{
				continue;
			}
			MarkBurntInstance(*Component, Index, Stumps->Contains(Component, Index));
			StampBurntGround(Transform.GetLocation());
			bChanged = true;
		}
		if (bChanged)
		{
			Component->MarkRenderStateDirty();
		}
	}
}

void URTPSVegetationGridSubsystem::MarkBurntInstance(UInstancedStaticMeshComponent& Component, int32 Index, bool bStump)
{
	if (Component.NumCustomDataFloats <= VegetationBurntChannel)
	{
		const int32 OldStride = Component.NumCustomDataFloats;
		const TArray<float> OldData = Component.PerInstanceSMCustomData;
		Component.SetNumCustomDataFloats(VegetationBurntChannel + 1);
		for (int32 Instance = 0; OldStride > 0 && Instance < Component.GetInstanceCount(); ++Instance)
		{
			Component.SetCustomData(Instance, MakeArrayView(OldData.GetData() + Instance * OldStride, OldStride));
		}
	}
	if (Component.PerInstanceSMCustomData[Index * Component.NumCustomDataFloats + VegetationBurntChannel] == 1.0f)
	{
		return;
	}
	FTransform Transform;
	if (!bStump && Component.GetInstanceTransform(Index, Transform))
	{
		Transform.SetScale3D(Transform.GetScale3D() * 0.35);
		Component.UpdateInstanceTransform(Index, Transform, false, false, true);
	}
	Component.SetCustomDataValue(Index, VegetationBurntChannel, 1.0f, false);
}
