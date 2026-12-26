#include "Grass/RTPSGrassLandscapeData.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Grass/RTPSGrassGrid.h"
#include "Grass/RTPSVegetationGridSubsystem.h"

#if WITH_EDITOR
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeUtils.h"
#include "Misc/PackageName.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
const FName NormalGrassLayer( TEXT( "Grass_Normal" ) );
const FName DryGrassLayer( TEXT( "Grass_Dry" ) );
const FName ValidationEditLayer( TEXT( "RTPS Grass Validation" ) );

ULandscapeLayerInfoObject* FindGrassLayer( const ALandscape& Landscape, FName Name )
{
    const FLandscapeTargetLayerSettings* Settings = Landscape.GetTargetLayers().Find( Name );
    return Settings ? Settings->LayerInfoObj.Get() : nullptr;
}

bool ReadGrassLayer( ULandscapeComponent& Component, ULandscapeLayerInfoObject* Layer,
    bool bReadEditLayer, TArray<uint8>& Bytes )
{
    // An unallocated layer is an intentional zero. An allocated layer that fails to read is unavailable.
    if( !Layer || !Component.GetWeightmapLayerAllocations( bReadEditLayer ).ContainsByPredicate(
        [Layer]( const FWeightmapLayerAllocationInfo& Allocation ) { return Allocation.LayerInfo == Layer; } ) )
    {
        return true;
    }
    FLandscapeComponentDataInterface Data( &Component );
    return Data.GetWeightmapTextureData( Layer, Bytes, bReadEditLayer ) && !Bytes.IsEmpty();
}
}
#endif

ARTPSGrassLandscapeData::ARTPSGrassLandscapeData()
{
    SetRootComponent( CreateDefaultSubobject<USceneComponent>( TEXT( "GrassWeightBounds" ) ) );
    PrimaryActorTick.bCanEverTick = false;
}

void ARTPSGrassLandscapeData::BeginPlay()
{
    Super::BeginPlay();
    if( auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>() )
    {
        Grid->AddLandscapeGrassData( *this );
    }
}

void ARTPSGrassLandscapeData::EndPlay( const EEndPlayReason::Type EndPlayReason )
{
    if( auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>() )
    {
        Grid->RemoveLandscapeGrassData( *this );
    }
    Super::EndPlay( EndPlayReason );
}

#if WITH_EDITOR
// World Partition can register the baked actor after the initial editor world setup.
void ARTPSGrassLandscapeData::PostRegisterAllComponents()
{
    Super::PostRegisterAllComponents();
    if( UWorld* World = GetWorld(); World && World->WorldType == EWorldType::Editor )
    {
        if( auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>() )
        {
            Grid->AddLandscapeGrassData( *this );
        }
    }
}

void ARTPSGrassLandscapeData::PostUnregisterAllComponents()
{
    if( UWorld* World = GetWorld(); World && World->WorldType == EWorldType::Editor )
    {
        if( auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>() )
        {
            Grid->RemoveLandscapeGrassData( *this );
        }
    }
    Super::PostUnregisterAllComponents();
}
#endif

bool ARTPSGrassLandscapeData::GetBakedWeights( FIntPoint Coordinates, FRTPSGrassLayerWeights& Weights ) const
{
    if( const FRTPSGrassLayerWeights* Cell = BakedWeights.Find( Coordinates ) )
    {
        Weights = *Cell;
        return true;
    }
    return false;
}

int32 ARTPSGrassLandscapeData::BakeLandscapeWeights()
{
#if WITH_EDITOR
    ALandscapeProxy* Proxy = Landscape.Get();
    ALandscape* Actor = Proxy ? Proxy->GetLandscapeActor() : nullptr;
    ULandscapeInfo* Info = Actor ? Actor->GetLandscapeInfo() : nullptr;
    if( !Info )
    {
        return INDEX_NONE;
    }
    ULandscapeLayerInfoObject* Normal = FindGrassLayer( *Actor, NormalGrassLayer );
    ULandscapeLayerInfoObject* Dry = FindGrassLayer( *Actor, DryGrassLayer );
    if( !Normal && !Dry )
    {
        return INDEX_NONE;
    }
    const ULandscapeEditLayerBase* EditLayer = BakeEditLayer.IsNone() ? nullptr : Actor->GetEditLayerConst( BakeEditLayer );
    if( !BakeEditLayer.IsNone() && !EditLayer )
    {
        return INDEX_NONE;
    }
    FScopedSetLandscapeEditingLayer Scope( Actor, EditLayer ? EditLayer->GetGuid() : FGuid() );
    const bool bReadEditLayer = EditLayer != nullptr;

    const FVector2D Center( GetActorLocation() );
    const FBox2D BakeBounds( Center - BakeHalfExtent, Center + BakeHalfExtent );
    TMap<FIntPoint, FRTPSGrassLayerWeights> Result;
    for( const auto& Entry : Info->XYtoComponentMap )
    {
        ULandscapeComponent* Component = Entry.Value;
        if( !IsValid( Component ) )
        {
            continue;
        }
        const double Size = Component->ComponentSizeQuads;
        const FTransform Transform = Component->GetComponentTransform();
        const FBox WorldBounds = FBox( FVector::ZeroVector, FVector( Size, Size, 0.0 ) ).TransformBy( Transform );
        const FBox2D Coverage( FVector2D( WorldBounds.Min ), FVector2D( WorldBounds.Max ) );
        if( !BakeBounds.Intersect( Coverage ) )
        {
            continue;
        }
        TArray<uint8> NormalBytes;
        TArray<uint8> DryBytes;
        if( !ReadGrassLayer( *Component, Normal, bReadEditLayer, NormalBytes )
            || !ReadGrassLayer( *Component, Dry, bReadEditLayer, DryBytes ) )
        {
            UE_LOG( LogTemp, Warning, TEXT( "Grass weight bake could not read %s" ), *Component->GetPathName() );
            return INDEX_NONE;
        }
        const FIntPoint First = FRTPSGrassGrid::WorldToCell( FVector2D(
            FMath::Max( Coverage.Min.X, BakeBounds.Min.X ), FMath::Max( Coverage.Min.Y, BakeBounds.Min.Y ) ) );
        const FIntPoint Last = FRTPSGrassGrid::WorldToCell( FVector2D(
            FMath::Min( Coverage.Max.X, BakeBounds.Max.X ), FMath::Min( Coverage.Max.Y, BakeBounds.Max.Y ) ) );
        for( int32 Y = First.Y; Y <= Last.Y; ++Y )
        {
            for( int32 X = First.X; X <= Last.X; ++X )
            {
                const FIntPoint Coordinates( X, Y );
                const FVector2D XY = FRTPSGrassGrid::CellToWorldCenter( Coordinates );
                const FVector World( XY, Transform.GetLocation().Z );
                const FVector Local = Transform.InverseTransformPosition( World );
                if( XY.X < BakeBounds.Min.X || XY.X >= BakeBounds.Max.X || XY.Y < BakeBounds.Min.Y
                    || XY.Y >= BakeBounds.Max.Y || Local.X < 0.0 || Local.X >= Size || Local.Y < 0.0 || Local.Y >= Size )
                {
                    continue;
                }
                FRTPSGrassLayerWeights Cell;
                Cell.Normal = NormalBytes.IsEmpty() ? 0.0f :
                    Component->GetLayerWeightAtLocation( World, Normal, &NormalBytes, bReadEditLayer );
                Cell.Dry = DryBytes.IsEmpty() ? 0.0f :
                    Component->GetLayerWeightAtLocation( World, Dry, &DryBytes, bReadEditLayer );
                Result.Add( Coordinates, Cell );
            }
        }
    }
    if( Result.IsEmpty() )
    {
        return INDEX_NONE;
    }
    Modify();
    BakedWeights = MoveTemp( Result );
    if (auto* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>())
    {
        Grid->AddLandscapeGrassData(*this);
    }
    MarkPackageDirty();
    return BakedWeights.Num();
#else
    return INDEX_NONE;
#endif
}

bool ARTPSGrassLandscapeData::PaintValidationWeights( FVector WorldCenter, uint8 Normal, uint8 Dry )
{
#if WITH_EDITOR
    if( !FParse::Param( FCommandLine::Get(), TEXT( "RTPSVerifyLandscapeGrass" ) ) )
    {
        return false;
    }
    ALandscapeProxy* Proxy = Landscape.Get();
    ALandscape* Actor = Proxy ? Proxy->GetLandscapeActor() : nullptr;
    ULandscapeInfo* Info = Actor ? Actor->GetLandscapeInfo() : nullptr;
    if( !Info || !Info->IsLandscapeEditableWorld() )
    {
        return false;
    }
    const ULandscapeEditLayerBase* EditLayer = Actor->GetEditLayerConst( ValidationEditLayer );
    if( !EditLayer )
    {
        EditLayer = Actor->GetEditLayerConst( Actor->CreateLayer( ValidationEditLayer ) );
    }
    if( !EditLayer )
    {
        return false;
    }

    FLandscapeEditDataInterface Edit( Info, EditLayer->GetGuid() );
    const FVector Local = Actor->LandscapeActorToWorld().InverseTransformPosition( WorldCenter );
    const FIntPoint Center( FMath::RoundToInt( Local.X ), FMath::RoundToInt( Local.Y ) );
    constexpr int32 Radius = 1;
    constexpr int32 Side = 2 * Radius + 1;
    const auto Paint = [&]( FName Name, uint8 Weight ) -> ULandscapeLayerInfoObject*
    {
        ULandscapeLayerInfoObject* Layer = FindGrassLayer( *Actor, Name );
        if( !Layer )
        {
            // UE 5.8 restores RF_Standalone in LayerInfo::PostLoad. An actor outer would pin the world.
            const FString Directory = FPackageName::GetLongPackagePath( Actor->GetWorld()->GetOutermost()->GetName() )
                / TEXT("GrassLayers");
            const FString AssetName = Name.ToString() + TEXT("_LayerInfo");
            const FString PackageName = Directory / AssetName;
            if( FPackageName::DoesPackageExist( PackageName ) || FindPackage( nullptr, *PackageName ) )
            {
                Layer = LoadObject<ULandscapeLayerInfoObject>( nullptr, *( PackageName + TEXT(".") + AssetName ) );
                if( !Layer || Layer->GetLayerName() != Name ||
                    Layer->GetBlendMethod() != ELandscapeTargetLayerBlendMethod::None )
                {
                    return nullptr;
                }
            }
            else
            {
                Layer = UE::Landscape::CreateTargetLayerInfo( Name, Directory, AssetName );
                if( !Layer ) return nullptr;
                Layer->SetBlendMethod( ELandscapeTargetLayerBlendMethod::None, false );
            }
            Actor->AddTargetLayer( Name, FLandscapeTargetLayerSettings( Layer ) );
        }
        TArray<uint8> Brush;
        Brush.Init( Weight, Side * Side );
        Edit.SetAlphaData( Layer, Center.X - Radius, Center.Y - Radius, Center.X + Radius, Center.Y + Radius,
            Brush.GetData(), Side );
        return Layer;
    };
    const auto NormalLayer = Paint( NormalGrassLayer, Normal );
    const auto DryLayer = Paint( DryGrassLayer, Dry );
    Edit.Flush();
    const auto Read = [&]( ULandscapeLayerInfoObject* Layer )
    {
        uint8 Weight = 0;
        Edit.GetWeightDataFast( Layer, Center.X, Center.Y, Center.X, Center.Y, &Weight, 1 );
        return Weight;
    };
    return NormalLayer && DryLayer && Read( NormalLayer ) == Normal && Read( DryLayer ) == Dry;
#else
    return false;
#endif
}
