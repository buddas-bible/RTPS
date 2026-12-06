#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollection.h"

namespace
{
constexpr TCHAR GrassMeshPath[] = TEXT("/Game/ThirdPerson/Maps/_GENERATED/Su/SM_Grass.SM_Grass");
constexpr TCHAR GrassMaterialPath[] = TEXT("/Game/Materials/M_Grass3.M_Grass3");
}

FIntPoint URTPSVegetationGridSubsystem::CellCoordinates(FVector WorldLocation)
{
	return FIntPoint(FMath::FloorToInt(WorldLocation.X / VegetationCellSizeCm), FMath::FloorToInt(WorldLocation.Y / VegetationCellSizeCm));
}

void URTPSVegetationGridSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	IndexUpdates = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddUObject(
		this, &URTPSVegetationGridSubsystem::OnIndexUpdated);
	LevelAdded = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &URTPSVegetationGridSubsystem::OnLevelAdded);
	LevelRemoved = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &URTPSVegetationGridSubsystem::OnLevelRemoved);
}

void URTPSVegetationGridSubsystem::Deinitialize()
{
	FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(IndexUpdates);
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAdded);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemoved);
	GetWorld()->GetTimerManager().ClearTimer(FireTimer);
	GetWorld()->GetTimerManager().ClearTimer(RestoreTimer);
	while (!FireEffects.IsEmpty())
	{
		StopFireEffect(FireEffects.CreateConstIterator().Key());
	}
	UpdateDistantFireEffects({}, FVector::ZeroVector);
	for (auto& Entry : BurntGroundTiles)
	{
		if (UDecalComponent* Decal = Entry.Value.Decal.Get())
		{
			Decal->DestroyComponent();
		}
	}
	BurntGroundTiles.Reset();
	DirtyBurntGroundTiles.Reset();
	Super::Deinitialize();
}

const UMaterialInterface* URTPSVegetationGridSubsystem::GetGrassMaterial(const UInstancedStaticMeshComponent& Component)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if (!Mesh || Mesh->GetPathName() != GrassMeshPath)
	{
		return nullptr;
	}
	const UMaterialInterface* Material = Component.GetMaterial(0);
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	return Base && Base->GetPathName() == GrassMaterialPath ? Material : nullptr;
}

void URTPSVegetationGridSubsystem::OnIndexUpdated(UInstancedStaticMeshComponent* Component,
	TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
	if (Component->GetWorld() != GetWorld() || Updates.IsEmpty() || !GetGrassMaterial(*Component))
	{
		return;
	}
	using EUpdate = FInstancedStaticMeshDelegates::EInstanceIndexUpdateType;
	InvalidateDistribution();
	for (const auto& Update : Updates)
	{
		if (Update.Type == EUpdate::Added)
		{
			bSpatialIndexDirty = true;
			QueueGrassRestore(Component);
		}
	}
}

float URTPSVegetationGridSubsystem::GetCellMoisture(FVector WorldLocation, float DefaultMoisture) const
{
	const float* Override = MoistureOverrides.Find(CellCoordinates(WorldLocation));
	return Override ? *Override : DefaultMoisture;
}

void URTPSVegetationGridSubsystem::SetCellMoisture(FVector WorldLocation, float Moisture)
{
	MoistureOverrides.Add(CellCoordinates(WorldLocation), FMath::Clamp(Moisture, 0.0f, 1.0f));
}

FRTPSVegetationCell URTPSVegetationGridSubsystem::GetCellAtLocation(FVector WorldLocation)
{
	const FIntPoint Coordinates = CellCoordinates(WorldLocation);
	FCachedCell& Cell = Cells.FindOrAdd(Coordinates);
	if (Cell.Revision != DistributionRevision)
	{
		FRTPSVegetationCell State;
		State.Coordinates = Coordinates;
		UWorld* World = GetWorld();
		URTPSGrassStumpSubsystem* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();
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
			for (const int32 Index : Component->GetInstancesOverlappingBox(Region, true))
			{
				FTransform Transform;
				if (!Component->GetInstanceTransform(Index, Transform, true)
					|| CellCoordinates(Transform.GetLocation()) != Coordinates)
				{
					continue;
				}
				if (State.InstanceCount++ == 0)
				{
					Cell.GroundZ = Transform.GetLocation().Z;
				}
				const float Remaining = Stumps->GetRemainingFraction(Component, Index);
				State.StumpCount += Remaining < 1.0f;
				State.Fuel += Remaining;
				if (Remaining < 1.0f)
				{
					State.StumpFuel += Remaining;
				}
			}
		}
		Cell.State = State;
		Cell.Revision = DistributionRevision;
	}

	float DefaultMoisture = 1.0f;
	UMaterialParameterCollection* Collection = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Materials/MPC_GrassInteraction.MPC_GrassInteraction"));
	if (Collection && Collection->GetParameterId(TEXT("Moisture")).IsValid())
	{
		DefaultMoisture = FMath::Clamp(UKismetMaterialLibrary::GetScalarParameterValue(this, Collection, TEXT("Moisture")), 0.0f, 1.0f);
	}
	FRTPSVegetationCell State = Cell.State;
	State.Moisture = GetCellMoisture(WorldLocation, DefaultMoisture);
	if (const FCellFire* Fire = FireStates.Find(Coordinates))
	{
		State.bBurnt = Fire->bBurnt;
		const float FuelFraction = State.bBurnt ? 0.0f : Fire->FuelFraction;
		State.BurnProgress = 1.0f - FuelFraction;
		State.Fuel *= FuelFraction;
		State.StumpFuel *= FuelFraction;
		State.bBurning = BurningCells.Contains(Coordinates);
		State.bStumpsBurning = State.bBurning && State.StumpFuel > 0.0f;
	}
	return State;
}

void URTPSVegetationGridSubsystem::DrawCell(FVector WorldLocation, float Duration)
{
	const FRTPSVegetationCell Cell = GetCellAtLocation(WorldLocation);
	const FVector Center((Cell.Coordinates.X + 0.5) * VegetationCellSizeCm,
		(Cell.Coordinates.Y + 0.5) * VegetationCellSizeCm, WorldLocation.Z);
	const FColor Color = Cell.bBurning ? FColor::Red : Cell.bBurnt ? FColor::Black : Cell.InstanceCount > 0
		? FMath::Lerp(FLinearColor(1, 0.35f, 0), FLinearColor(0, 0.8f, 1), Cell.Moisture).ToFColor(true)
		: FColor::Silver;
	DrawDebugBox(GetWorld(), Center, FVector(VegetationCellSizeCm * 0.5, VegetationCellSizeCm * 0.5, 5), Color, false, Duration);
	DrawDebugString(GetWorld(), Center + FVector(0, 0, 15),
		FString::Printf(TEXT("Grass %d  Stumps %d  Moisture %.2f  Fuel %.2f%s"),
			Cell.InstanceCount, Cell.StumpCount, Cell.Moisture, Cell.Fuel,
			Cell.bBurning ? TEXT("  Burning") : Cell.bBurnt ? TEXT("  Burnt") : TEXT("")), nullptr, Color, Duration);
}
