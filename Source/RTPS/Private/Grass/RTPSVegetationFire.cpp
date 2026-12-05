#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Engine/World.h"

namespace
{
constexpr float VegetationFireUpdateSeconds = 0.25f;
constexpr float VegetationSpreadDelaySeconds = 1.0f;
constexpr float VegetationBurnDurationSeconds = 4.0f;
constexpr float VegetationIgnitionMoistureLimit = 0.6f;
constexpr float VegetationMinimumFuel = 0.0001f;
const FIntPoint VegetationFireNeighbors[] = {
	FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)
};
}

bool URTPSVegetationGridSubsystem::TryIgniteCell(FVector WorldLocation)
{
	const FRTPSVegetationCell Cell = GetCellAtLocation(WorldLocation);
	if (Cell.bBurning || Cell.InstanceCount == 0
		|| Cell.Moisture >= VegetationIgnitionMoistureLimit || Cell.Fuel <= VegetationMinimumFuel)
	{
		return false;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	FCellFire& Fire = FireStates.FindOrAdd(Cell.Coordinates);
	Fire.FuelPerSecond = Cell.Fuel / VegetationBurnDurationSeconds;
	Fire.IgnitedAt = Now;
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
	TSet<FIntPoint> SpreadTargets;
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
			It.RemoveCurrent();
			continue;
		}

		const float BurnSeconds = static_cast<float>(Now - FMath::Max(PreviousTick, Fire.IgnitedAt));
		const float FuelUsed = FMath::Min(Cell.Fuel, Fire.FuelPerSecond * BurnSeconds);
		Fire.ConsumedFuel += FuelUsed;
		if (Cell.Fuel - FuelUsed <= VegetationMinimumFuel)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Now - Fire.IgnitedAt >= VegetationSpreadDelaySeconds)
		{
			for (const FIntPoint& Offset : VegetationFireNeighbors)
			{
				SpreadTargets.Add(Coordinates + Offset);
			}
		}
	}

	// Start new fires after the current update so they cannot spread again on this tick.
	for (const FIntPoint& Coordinates : SpreadTargets)
	{
		TryIgniteCell(CellCenter(Coordinates));
	}
	if (BurningCells.IsEmpty())
	{
		GetWorld()->GetTimerManager().ClearTimer(FireTimer);
	}
}
