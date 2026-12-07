#pragma once

#include "CoreMinimal.h"
#include "InstancedStaticMeshDelegates.h"
#include "Subsystems/WorldSubsystem.h"
#include "TimerManager.h"
#include "RTPSVegetationGridSubsystem.generated.h"

class UDecalComponent;
class UMaterialInterface;
class UTexture2D;
class UNiagaraComponent;
class UNiagaraSystem;

USTRUCT(BlueprintType)
struct FRTPSVegetationCell
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	FIntPoint Coordinates = FIntPoint::ZeroValue;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	int32 InstanceCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	int32 StumpCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	float Moisture = 1.0f;

	/** Total fuel in blade units. Each intact blade has one unit. */
	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	float Fuel = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	float StumpFuel = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	bool bStumpsBurning = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	bool bBurning = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	bool bBurnt = false;

	UPROPERTY(BlueprintReadOnly, Category = "Vegetation")
	float BurnProgress = 0.0f;
};

UCLASS()
class URTPSVegetationGridSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;
	void OnWorldBeginPlay(UWorld& InWorld) override;

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	FRTPSVegetationCell GetCellAtLocation(FVector WorldLocation);

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	void SetCellMoisture(FVector WorldLocation, float Moisture);

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	void DrawCell(FVector WorldLocation, float Duration = 2.0f);

	/** Applies an ignition source to the vegetation cell at this location. */
	UFUNCTION(BlueprintCallable, Category = "Vegetation|Fire")
	bool TryIgniteCell(FVector WorldLocation);

	float GetCellMoisture(FVector WorldLocation, float DefaultMoisture) const;
	void InvalidateDistribution() { ++DistributionRevision; }
	static const UMaterialInterface* GetGrassMaterial(const UInstancedStaticMeshComponent& Component);
	bool IsBurnt(FVector WorldLocation) const;
	TArray<UInstancedStaticMeshComponent*> QueryGrassComponents(const FBox2D& Region);
	void RememberCut(FVector Root, float RemainingFraction);
	static FIntPoint CellCoordinates(FVector WorldLocation);

private:
	static constexpr double VegetationCellSizeCm = 100.0;
	static FIntPoint ChunkCoordinates(FVector2D Location);

	struct FCellFire
	{
		float FuelFraction = 1.0f;
		float FuelFractionPerSecond = 0.0f;
		double IgnitedAt = 0.0;
		bool bConsumesGrass = false;
		TOptional<FIntPoint> SpreadFrom;
		bool bBurnt = false;
	};

	TMap<FIntPoint, FCellFire> FireStates;
	TSet<FIntPoint> BurningCells;
	FTimerHandle FireTimer;
	double LastFireTick = 0.0;
	bool TryIgniteCell(FVector WorldLocation, TOptional<FIntPoint> SpreadFrom);
	void UpdateFire();
	void ApplyBurntAppearance(FIntPoint Coordinates);
	void MarkBurntInstance(UInstancedStaticMeshComponent& Component, int32 Index);
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> VegetationFireSystem;

	UNiagaraComponent* SpawnVegetationFire(const FVector& Location) const;
	void UpdateFireEffect(const FRTPSVegetationCell& Cell);
	void UpdateVisibleFireEffects();
	void UpdateDistantFireEffects(TSet<FIntPoint> DistantCells, const FVector& Eye);
	void StopFireEffect(FIntPoint Coordinates);
	void StampBurntGround(FVector Root);
	void UpdateBurntGroundMasks();

	struct FBurntGroundTile
	{
		TArray<FColor> Pixels;
		TWeakObjectPtr<UTexture2D> Texture;
		TWeakObjectPtr<UDecalComponent> Decal;
		double MinZ = TNumericLimits<double>::Max();
		double MaxZ = TNumericLimits<double>::Lowest();
	};
	TMap<FIntPoint, FBurntGroundTile> BurntGroundTiles;
	TSet<FIntPoint> DirtyBurntGroundTiles;
	FVector GetFireVisualLocation(FIntPoint Coordinates) const;
	FVector GetFireWind() const;

	TMap<FIntPoint, TWeakObjectPtr<UNiagaraComponent>> FireEffects;
	TMap<FIntPoint, TWeakObjectPtr<UNiagaraComponent>> DistantFireEffects;

	struct FCachedCell
	{
		FRTPSVegetationCell State;
		double GroundZ = 0.0;
		uint64 Revision = 0;
	};

	TMap<FIntPoint, FCachedCell> Cells;
	TMap<FIntPoint, float> MoistureOverrides;
	uint64 DistributionRevision = 1;
	FDelegateHandle IndexUpdates;
	FDelegateHandle LevelAdded;
	FDelegateHandle LevelRemoved;
	FTimerHandle RestoreTimer;
	bool bSpatialIndexDirty = true;
	TMap<FIntPoint, TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>> GrassChunks;
	TSet<TWeakObjectPtr<UInstancedStaticMeshComponent>> PendingRestore;

	struct FCutRoot
	{
		double CutTime;
		float RemainingFraction;
	};
	TMap<FIntPoint, TMap<FIntVector, FCutRoot>> CutChunks;
	void RestoreGeneratedGrass();
	void QueueGrassRestore(UInstancedStaticMeshComponent* Component);
	void OnLevelAdded(ULevel* Level, UWorld* World);
	void OnLevelRemoved(ULevel* Level, UWorld* World);

	void OnIndexUpdated(UInstancedStaticMeshComponent* Component,
		TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates);
};
