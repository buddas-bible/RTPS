#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"

#include "InstancedStaticMeshDelegates.h"
#include "Subsystems/WorldSubsystem.h"
#include "TimerManager.h"

#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSGrassTypes.h"
#include "Grass/RTPSGrassMap.h"
#include "Grass/RTPSGrassState.h"
#include "Grass/RTPSGrassFire.h"
#include "Grass/RTPSGrassFireEffectManager.h"

#include "RTPSVegetationGridSubsystem.generated.h"

class UDecalComponent;
class UMaterialInterface;
class UTexture2D;
class UNiagaraSystem;
class UPCGComponent;
class ARTPSGrassLandscapeData;
struct FRTPSGrassLayerWeights;
struct FRTPSGrassRenderCell;

USTRUCT( BlueprintType )
struct FRTPSGrassMapSample
{
    GENERATED_BODY()

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    FIntPoint Coordinates = FIntPoint::ZeroValue;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    FIntPoint ChunkCoordinates = FIntPoint::ZeroValue;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    FIntPoint LocalCoordinates = FIntPoint::ZeroValue;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    ERTPSGrassType Type = ERTPSGrassType::None;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    ERTPSGrassDataSource Source = ERTPSGrassDataSource::Unknown;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    double GroundZ = 0.0;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    int32 AuthoredRootCount = 0;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    bool bHasLandscapeWeights = false;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    FString LandscapeDataPath;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float LandscapeNormalWeight = 0.0f;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float LandscapeDryWeight = 0.0f;
};

USTRUCT( BlueprintType )
struct FRTPSVegetationCell
{
    GENERATED_BODY()

#pragma region Distribution

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    FIntPoint Coordinates = FIntPoint::ZeroValue;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    int32 InstanceCount = 0;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    int32 StumpCount = 0;

#pragma endregion

#pragma region Combustion

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float Moisture = 1.0f;

    /** Total fuel in blade units. Each intact blade has one unit. */
    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float Fuel = 0.0f;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float StumpFuel = 0.0f;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    bool bStumpsBurning = false;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    bool bBurning = false;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    bool bBurnt = false;

    UPROPERTY( BlueprintReadOnly, Category = "Vegetation" )
    float BurnProgress = 0.0f;

#pragma endregion
};

UCLASS()
class URTPSVegetationGridSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
#pragma region Lifecycle

    void Initialize( FSubsystemCollectionBase& Collection ) override;
    void Deinitialize() override;
    void OnWorldBeginPlay( UWorld& InWorld ) override;

#pragma endregion

public:
#pragma region Cell Query

    FVector GetFireWind() const;

    UFUNCTION( BlueprintCallable, Category = "Vegetation" )
    FRTPSVegetationCell GetCellAtLocation( FVector WorldLocation );

    UFUNCTION( BlueprintCallable, Category = "Vegetation" )
    FRTPSGrassMapSample GetGrassMapSample( FVector WorldLocation );

    void AddLandscapeGrassData( ARTPSGrassLandscapeData& Data );
    void RemoveLandscapeGrassData( ARTPSGrassLandscapeData& Data );

#pragma endregion

public:
#pragma region Moisture

    UFUNCTION( BlueprintCallable, Category = "Vegetation" )
    void SetCellMoisture( FVector WorldLocation, float Moisture );

    float GetCellMoisture(
        FVector WorldLocation,
        float DefaultMoisture ) const;

#pragma endregion

public:
#pragma region Fire

    /** Applies an ignition source to the vegetation cell at this location. */
    UFUNCTION( BlueprintCallable, Category = "Vegetation|Fire" )
    bool TryIgniteCell( FVector WorldLocation );

    bool IsBurnt( FVector WorldLocation ) const;
    int32 NumBurningCells() const { return GrassFire.GetBurningCells().Num(); }

    /** Query live fuel at a walkable surface, independent of the fire VFX and scorch mask. */
    bool IsBurningAtSurface( FVector Surface, double HeightTolerance );

    const FRTPSGrassStateCell* FindFireState( FIntPoint Cell ) const { return GrassState.FindCell( Cell ); }

#pragma endregion

public:
#pragma region Grass Distribution

    TArray<int32> QueryGrassRoots(UInstancedStaticMeshComponent& Component, const FBox& Bounds) const;

    void InvalidateDistribution() { ++DistributionRevision; }

    void SetBendField(class UTextureRenderTarget2D* Target, float InverseExtent);

    UFUNCTION(BlueprintCallable, Category="Grass|Lighting")
    void SetMeadowLeafLighting(FLinearColor KeyDirection, float Phase);

    static const UMaterialInterface* GetGrassMaterial(
        const UInstancedStaticMeshComponent& Component );

    TArray<UInstancedStaticMeshComponent*> QueryGrassComponents(
        const FBox2D& Region );

#pragma endregion

public:
#pragma region Grass Cut

    void RememberCut( FVector Root, float RemainingFraction );

#pragma endregion

public:
#pragma region Grid Coordinates

    static FIntPoint CellCoordinates( FVector WorldLocation );

#pragma endregion

public:
#pragma region Debug

    UFUNCTION( BlueprintCallable, Category = "Vegetation" )
    void DrawCell( FVector WorldLocation, float Duration = 2.0f );

    UFUNCTION( BlueprintPure,
        Category = "Vegetation|Fire",
        meta = ( DevelopmentOnly ) )
    float SampleBurntGround( FVector WorldLocation ) const;

#pragma endregion

private:
#pragma region Internal Types

    struct FBurntGroundTile
    {
        TArray<FColor> Pixels;
        TArray<float> Coverage;

        TWeakObjectPtr<UTexture2D> Texture;
        TWeakObjectPtr<UDecalComponent> Decal;

        double MinZ = TNumericLimits<double>::Max();
        double MaxZ = TNumericLimits<double>::Lowest();
    };

    struct FCachedGrassDistribution
    {
        int32 InstanceCount = 0;
        int32 StumpCount = 0;
        float Fuel = 0.0f;
        float StumpFuel = 0.0f;

        double GroundZ = 0.0;
        uint64 Revision = 0;
    };

    struct FCutRoot
    {
        double CutTime;
        float RemainingFraction;
    };

#pragma endregion

private:
#pragma region Grid Coordinates

    static FIntPoint ChunkCoordinates( FVector2D Location );

#pragma endregion

private:
#pragma region Grass Map

    friend class FRTPSGrassMapNeighborhoodTest;

    const FCachedGrassDistribution& GetCachedGrassDistribution( const FIntPoint& Coordinates );
    static ERTPSGrassType ClassifyGrass( float Moisture );
    bool IsPCGExecuting() const;
    void PopulateGrassMapCell( const FIntPoint& Coordinates, float DefaultMoisture, bool bPCGExecuting );
    void PopulateGrassMapNeighborhood( const FIntPoint& Coordinates, float DefaultMoisture, bool bPCGExecuting );

    struct FPCGGrassCell
    {
        ERTPSGrassType Type = ERTPSGrassType::None;
        double GroundZ = 0.0;
        int32 RootCount = 0;
        ERTPSGrassDataSource Source = ERTPSGrassDataSource::PCG;

        void Add( ERTPSGrassType InType, double InGroundZ, int32 InRootCount,
            ERTPSGrassDataSource InSource = ERTPSGrassDataSource::PCG );
    };

    struct FPCGGrassSource
    {
        TMap<FIntPoint, FPCGGrassCell> Cells;
        FBox2D GrassBounds = FBox2D( ForceInit );
        bool bAwaitingGeneration = false;
    };

    void TrackPCGGrassSource( UPCGComponent& PCG );
    void UntrackPCGGrassSource( UPCGComponent& PCG );
    void RefreshPCGGrassSource( UPCGComponent* PCG );
    void InvalidatePCGGrassSource( UPCGComponent* PCG );
    bool GetAuthoredGrassCell( const FIntPoint& Coordinates, FPCGGrassCell& OutCell ) const;
    const ARTPSGrassLandscapeData* GetLandscapeGrassWeights(
        const FIntPoint& Coordinates, FRTPSGrassLayerWeights& Weights ) const;
    static TOptional<ERTPSGrassType> ResolveLandscapeGrassType( const FRTPSGrassLayerWeights& Weights );

#pragma endregion

private:
#pragma region Fire Integration

    void UpdateFire();

    struct FRootIndex
    {
        TMap<FIntPoint, TArray<int32>> Cells;
        TArray<FIntPoint> Keys;
        FTransform Transform;
    };
    TMap<TWeakObjectPtr<UInstancedStaticMeshComponent>, FRootIndex> RootIndices;
    void UpdateRootIndices(UInstancedStaticMeshComponent& Component,
        TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates);

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> FireStateTexture;
    UPROPERTY(Transient)
    TObjectPtr<class UTextureRenderTarget2D> BendField;
    float BendInverseExtent = 0.f;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> GrassTypeTexture;
    TMap<FIntPoint, uint8> GrassTypePixels;
    FTimerHandle TypeRefreshTimer;
    void ScheduleGrassTypeRefresh();
    void RefreshGrassTypes();
    void BindGroundMaps(ULevel* AddedLevel = nullptr);
#if WITH_EDITOR
    TWeakObjectPtr<UMaterialInterface> PreviewGrass;
    FTSTicker::FDelegateHandle PreviewRefresh;
    bool RefreshGrassPreview(float DeltaSeconds);
#endif
    UPROPERTY(Transient)
    TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<class UMaterialInstanceDynamic>> FireMaterials;
    FLinearColor LeafKey = FLinearColor::Black;
    float LeafPhase = -1.f;
    void ApplyLeafLighting(UMaterialInstanceDynamic& Material) const;
    void BindFireState(UInstancedStaticMeshComponent& Component);
    bool WriteFireState(FIntPoint Coordinates, bool bConsumed);
    void QueueConsumed(FIntPoint Coordinates);
    void FlushConsumed();
    FTimerHandle ConsumptionTimer;
    TMap<TWeakObjectPtr<UInstancedStaticMeshComponent>, TSet<FIntPoint>> PendingConsumption;

    void ApplyBurntAppearance( FIntPoint Coordinates, const FRTPSGrassStateCell& State );

    void ApplyGrassInstanceUpdates(
        UInstancedStaticMeshComponent& Component,
        const TMap<int32, FRTPSGrassRenderCell>& Updates );

#pragma endregion

private:
#pragma region Fire Effects

    void UpdateVisibleFireEffects( const FVector& WorldWind );

#pragma endregion

private:
#pragma region Burnt Ground

    FVector GetBurntGroundStampLocation( FIntPoint Coordinates ) const;

    void StampBurntGround(
        FVector Center,
        const FRTPSGrassStateCell& State,
        float PreviousProgress );

    void UpdateBurntGroundMasks();

#pragma endregion

private:
#pragma region Environment

    float GetDefaultGrassMoisture() const;

#pragma endregion

private:
#pragma region Grass Restoration

    void RestoreGeneratedGrass();
    void ScheduleGrassRestore();
    bool IsGrassRestorePending( const FIntPoint& Coordinates ) const;

    void QueueGrassRestore(
        UInstancedStaticMeshComponent* Component );

#pragma endregion

private:
#pragma region Event Callbacks

    void OnLevelAdded( ULevel* Level, UWorld* World );

    void OnLevelRemoved( ULevel* Level, UWorld* World );

    void OnIndexUpdated(
        UInstancedStaticMeshComponent* Component,
        TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates );

#pragma endregion

private:
#pragma region Grass System

    FRTPSGrassMap GrassMap;
    TMap<TWeakObjectPtr<UPCGComponent>, FPCGGrassSource> PCGGrassSources;
    TSet<TWeakObjectPtr<ARTPSGrassLandscapeData>> LandscapeGrassSources;
    mutable TMap<FString, TSet<FString>> ReportedLandscapeWeightConflicts;
    // The world applies fire transitions as they happen instead of consuming a dirty-cell batch.
    FRTPSGrassState GrassState{ /* bInTrackDirtyCells */ false };

    FRTPSGrassFire GrassFire{ GrassMap, GrassState };

    FRTPSGrassFireEffectManager GrassFireEffectManager;

#pragma endregion

private:
#pragma region Data

#pragma region Fire Timing

    FTimerHandle FireTimer;

#pragma endregion

#pragma region Fire Effects Data

    UPROPERTY( Transient )
    TObjectPtr<UNiagaraSystem> VegetationFireSystem;

#pragma endregion

#pragma region Burnt Ground Data

    UPROPERTY( Transient )
    TObjectPtr<UMaterialInterface> BurntGroundMaterial;

    TMap<FIntPoint, FBurntGroundTile> BurntGroundTiles;
    TSet<FIntPoint> DirtyBurntGroundTiles;

#pragma endregion

#pragma region Cell Cache

    TMap<FIntPoint, FCachedGrassDistribution> GrassDistribution;
    TMap<FIntPoint, float> MoistureOverrides;

    uint64 DistributionRevision = 1;

#pragma endregion

#pragma region Spatial Index

    bool bSpatialIndexDirty = true;

    TMap<FIntPoint, TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>>> GrassChunks;

#pragma endregion

#pragma region Grass Restoration Data

    FTimerHandle RestoreTimer;

    TSet<TWeakObjectPtr<UInstancedStaticMeshComponent>> PendingRestore;

#pragma endregion

#pragma region Grass Cut Data

    TMap<FIntPoint, TMap<FIntVector, FCutRoot>> CutChunks;

#pragma endregion

#pragma region Delegate Handles

    FDelegateHandle IndexUpdates;
    FDelegateHandle LevelAdded;
    FDelegateHandle LevelRemoved;

#pragma endregion

#pragma endregion
};
