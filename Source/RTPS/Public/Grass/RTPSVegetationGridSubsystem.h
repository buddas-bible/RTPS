#pragma once

#include "CoreMinimal.h"
#include "InstancedStaticMeshDelegates.h"
#include "Subsystems/WorldSubsystem.h"
#include "RTPSVegetationGridSubsystem.generated.h"

class UMaterialInterface;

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
};

UCLASS()
class URTPSVegetationGridSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	FRTPSVegetationCell GetCellAtLocation(FVector WorldLocation);

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	void SetCellMoisture(FVector WorldLocation, float Moisture);

	UFUNCTION(BlueprintCallable, Category = "Vegetation")
	void DrawCell(FVector WorldLocation, float Duration = 2.0f);

	float GetCellMoisture(FVector WorldLocation, float DefaultMoisture) const;
	void InvalidateDistribution() { ++DistributionRevision; }
	static const UMaterialInterface* GetGrassMaterial(const UInstancedStaticMeshComponent& Component);

private:
	struct FCachedCell
	{
		FRTPSVegetationCell State;
		uint64 Revision = 0;
	};

	TMap<FIntPoint, FCachedCell> Cells;
	TMap<FIntPoint, float> MoistureOverrides;
	uint64 DistributionRevision = 1;
	FDelegateHandle IndexUpdates;

	void OnIndexUpdated(UInstancedStaticMeshComponent* Component,
		TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates);
};
