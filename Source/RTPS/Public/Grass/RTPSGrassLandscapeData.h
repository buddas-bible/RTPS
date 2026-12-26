#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTPSGrassLandscapeData.generated.h"

class ALandscapeProxy;

USTRUCT( BlueprintType )
struct FRTPSGrassLayerWeights
{
    GENERATED_BODY()

    UPROPERTY( BlueprintReadOnly, Category = "Grass" )
    float Normal = 0.0f;

    UPROPERTY( BlueprintReadOnly, Category = "Grass" )
    float Dry = 0.0f;
};

/** Stores a bounded region's painted Landscape weights on the same world grid as GrassMap. */
UCLASS()
class ARTPSGrassLandscapeData : public AActor
{
    GENERATED_BODY()

public:
    ARTPSGrassLandscapeData();
    void BeginPlay() override;
    void EndPlay( const EEndPlayReason::Type EndPlayReason ) override;
#if WITH_EDITOR
    void PostRegisterAllComponents() override;
    void PostUnregisterAllComponents() override;
#endif

    UFUNCTION( BlueprintCallable, CallInEditor, Category = "Grass|Landscape" )
    int32 BakeLandscapeWeights();

    UFUNCTION( BlueprintCallable, Category = "Grass|Landscape" )
    bool GetBakedWeights( FIntPoint Coordinates, FRTPSGrassLayerWeights& Weights ) const;
    const TMap<FIntPoint, FRTPSGrassLayerWeights>& GetBakedCells() const { return BakedWeights; }
    int32 GetBakePriority() const { return BakePriority; }

    UFUNCTION( BlueprintCallable, Category = "Grass|Validation", meta = ( DevelopmentOnly ) )
    bool PaintValidationWeights( FVector WorldCenter, uint8 Normal, uint8 Dry );

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FRTPSGrassMapNeighborhoodTest;
#endif

    UPROPERTY( EditInstanceOnly, Category = "Grass|Landscape" )
    int32 BakePriority = 0;

#if WITH_EDITORONLY_DATA
    // Baking needs a loaded editor landscape. PIE only needs BakedWeights and
    // must not import a separate World Partition actor through this reference.
    UPROPERTY( EditInstanceOnly, Category = "Grass|Landscape" )
    TSoftObjectPtr<ALandscapeProxy> Landscape;

    UPROPERTY( EditInstanceOnly, Category = "Grass|Landscape", meta = ( ClampMin = "100" ) )
    FVector2D BakeHalfExtent = FVector2D( 1600.0 );

    UPROPERTY( EditInstanceOnly, Category = "Grass|Landscape",
        meta = ( ToolTip = "Optional Landscape Edit Layer. Leave empty to bake the combined weightmaps." ) )
    FName BakeEditLayer;
#endif

    UPROPERTY( VisibleInstanceOnly, Category = "Grass|Landscape" )
    TMap<FIntPoint, FRTPSGrassLayerWeights> BakedWeights;
};
