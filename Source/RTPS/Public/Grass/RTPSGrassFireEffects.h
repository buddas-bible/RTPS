#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"

class FRTPSGrassMap;
class FRTPSGrassFire;

struct FRTPSGrassFireEffectCell
{
    FIntPoint Coordinates = FIntPoint::ZeroValue;
    FVector Location = FVector::ZeroVector;

    float BurnProgress = 0.0f;
    float IntensityScale = 1.0f;
};

struct FRTPSGrassFireEffectGroup
{
    FIntPoint Coordinates = FIntPoint::ZeroValue;
    FVector Location = FVector::ZeroVector;

    int32 BurningCellCount = 0;
};

struct FRTPSGrassFireEffectSelection
{
    TArray<FRTPSGrassFireEffectCell> NearEffects;
    TArray<FRTPSGrassFireEffectGroup> FarEffects;
};

class FRTPSGrassFireEffects
{
private:
#pragma region Constants

    static constexpr double NearDistanceCm = 3500.0;
    static constexpr double FarDistanceCm = 12000.0;

    static constexpr int32 MaxNearEffects = 24;
    static constexpr int32 MaxFarEffects = 8;

    static constexpr int32 FarGroupResolution = 8;

#pragma endregion

public:
#pragma region Effect Selection

    static void SelectEffects(
        const FRTPSGrassMap& GrassMap,
        const FRTPSGrassFire& GrassFire,
        const FVector& ViewerLocation,
        FRTPSGrassFireEffectSelection& OutSelection );

#pragma endregion

public:
#pragma region Near Effects

    static void SelectNearEffects(
        const TArray<FRTPSGrassFireEffectCell>& Candidates,
        const FVector& ViewerLocation,
        TArray<FRTPSGrassFireEffectCell>& OutNearEffects );

#pragma endregion

public:
#pragma region Far Effects

    static void SelectFarEffects(
        const TArray<FRTPSGrassFireEffectCell>& Candidates,
        const FVector& ViewerLocation,
        TArray<FRTPSGrassFireEffectGroup>& OutFarEffects );

#pragma endregion

public:
#pragma region Effect Collection

    static void CollectCandidates(
        const FRTPSGrassMap& GrassMap,
        const FRTPSGrassFire& GrassFire,
        const FVector& ViewerLocation,
        double MaxDistance,
        TArray<FRTPSGrassFireEffectCell>& OutCandidates );

#pragma endregion
};
