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
	float GetRemainingFraction(UInstancedStaticMeshComponent* Component, int32 Index);
	static double GetFadeAlpha(double CutTime, double Now);
	bool Track(UInstancedStaticMeshComponent* Component, int32 Index, float RemainingFraction, double CutTime,
		double FadeAlpha = 0.0);
	bool RemoveGrassInstances(UInstancedStaticMeshComponent& Component, TArray<int32>& Indices);

private:
	struct FStump
	{
		FTransform Original;
		FTransform Expected;
		double CutTime = 0;
		float RemainingFraction = 1.0f;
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

	static bool ApplyFade(UInstancedStaticMeshComponent& Component, int32 Index, FStump& Stump, double Alpha);
	void UpdateStumps();
	void OnIndexUpdated(UInstancedStaticMeshComponent* Component,
		TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates);
};
