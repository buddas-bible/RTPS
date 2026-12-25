#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"

class UInstancedStaticMeshComponent;
class UNiagaraSystem;

struct FRTPSGrassCutPiece
{
	TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
	int32 InstanceIndex = INDEX_NONE;
	FTransform SourceTransform;
	double CutT = 0.0;
	float Moisture = 1.0f;
	float Fuel = 0.0f;
	bool bIgnited = false;
	TStaticArray<FVector, 3> Stump;
	TStaticArray<FVector, 3> Tip;
};


// One sphere swept along a short section of the actual weapon trajectory.
struct FRTPSBladePath
{
    FVector Start;
    FVector End;
    float Radius;
    float SampleTime = 0;
};

namespace RTPSGrassCut
{
    void ResetMeadowMask(AActor& Owner);
    // An empty path is the legacy circular cut. A blade path additionally tests leaf height.
    int32 Capture(AActor& Owner, UNiagaraSystem* Effect, TArray<FRTPSGrassCutPiece>& Pieces,
        FVector Center, float Radius, TConstArrayView<FRTPSBladePath> Path = {},
        TFunctionRef<void(FVector)> BeforeCellCut = [](FVector){});
    int32 Spawn(AActor& Owner, UNiagaraSystem* Effect, TConstArrayView<FRTPSGrassCutPiece> Pieces);
}
