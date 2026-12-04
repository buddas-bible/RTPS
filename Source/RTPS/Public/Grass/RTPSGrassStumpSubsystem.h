#pragma once

#include "CoreMinimal.h"
#include "InstancedStaticMeshDelegates.h"
#include "Subsystems/WorldSubsystem.h"
#include "TimerManager.h"
#include "RTPSGrassStumpSubsystem.generated.h"

UCLASS()
class URTPSGrassStumpSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;
	bool Contains(UInstancedStaticMeshComponent* Component, int32 Index);
	void Track(UInstancedStaticMeshComponent* Component, int32 Index);

private:
	struct FStump
	{
		FTransform Original;
		FTransform Expected;
		double CutTime = 0;
	};

	struct FComponentStumps
	{
		int32 InstanceCount = 0;
		TMap<int32, FStump> Stumps;
	};

	TMap<TWeakObjectPtr<UInstancedStaticMeshComponent>, FComponentStumps> Pending;
	FTimerHandle Timer;
	FDelegateHandle IndexUpdates;
	bool bRemoving = false;

	void UpdateStumps();
	void OnIndexUpdated(UInstancedStaticMeshComponent* Component,
		TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates);
};
