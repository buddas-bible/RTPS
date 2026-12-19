#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollection.h"
#include "PCGComponent.h"


#pragma region Constants

namespace
{

constexpr TCHAR GrassMeshPath[] = TEXT("/Game/ThirdPerson/Maps/_GENERATED/Su/SM_Grass.SM_Grass");
constexpr TCHAR GrassMaterialPath[] = TEXT("/Game/Materials/M_Grass3.M_Grass3");

}

#pragma endregion

#pragma region Lifecycle

void URTPSVegetationGridSubsystem::Initialize( FSubsystemCollectionBase& Collection )
{
	// 월드 서브시스템 초기화 시, 인스턴스 인덱스 업데이트 및 레벨 추가/제거 이벤트를 구독합니다.
	Super::Initialize( Collection );
	IndexUpdates = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddUObject(
		this, &URTPSVegetationGridSubsystem::OnIndexUpdated );

	// 월드에 레벨이 추가되거나 제거될 때 호출되는 델리게이트를 등록합니다.
	LevelAdded = FWorldDelegates::LevelAddedToWorld.AddUObject( this, &URTPSVegetationGridSubsystem::OnLevelAdded );
	LevelRemoved = FWorldDelegates::LevelRemovedFromWorld.AddUObject( this, &URTPSVegetationGridSubsystem::OnLevelRemoved );
}

void URTPSVegetationGridSubsystem::Deinitialize()
{
	FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove( IndexUpdates );
	FWorldDelegates::LevelAddedToWorld.Remove( LevelAdded );
	FWorldDelegates::LevelRemovedFromWorld.Remove( LevelRemoved );

	GetWorld()->GetTimerManager().ClearTimer( FireTimer );
	GetWorld()->GetTimerManager().ClearTimer( RestoreTimer );
	GetWorld()->GetTimerManager().ClearTimer(ConsumptionTimer);
	PendingRestore.Reset();
	CutChunks.Reset();
	LandscapeGrassSources.Reset();
	ReportedLandscapeWeightConflicts.Reset();
	while( !PCGGrassSources.IsEmpty() )
	{
		const auto Entry = PCGGrassSources.CreateConstIterator();
		if( UPCGComponent* PCG = Entry.Key().Get() )
		{
			UntrackPCGGrassSource( *PCG );
		}
		else
		{
			PCGGrassSources.Remove( Entry.Key() );
		}
	}

	for( auto& Entry : BurntGroundTiles )
	{
		if( UDecalComponent* Decal = Entry.Value.Decal.Get() )
		{
			Decal->DestroyComponent();
		}
	}

	BurntGroundTiles.Reset();
	DirtyBurntGroundTiles.Reset();

	GrassFireEffectManager.Clear();

	GrassFire.ExtinguishAll();

	GrassState.Reset();
	GrassMap.Reset();

    GetWorld()->GetTimerManager().ClearTimer(TypeRefreshTimer);
#if WITH_EDITOR
    FTSTicker::RemoveTicker(PreviewRefresh);
    if (PreviewGrass.IsValid() && GrassTypeTexture)
    {
        PreviewGrass->OverrideTexture(GrassTypeTexture, nullptr, GetWorld()->GetFeatureLevel());
    }
#endif
	Super::Deinitialize();
}

#pragma endregion

#pragma region Cell Query

FRTPSVegetationCell URTPSVegetationGridSubsystem::GetCellAtLocation( FVector WorldLocation )
{
	const FIntPoint Coordinates = CellCoordinates( WorldLocation );

	const FCachedGrassDistribution& Distribution = GetCachedGrassDistribution( Coordinates );
	FRTPSVegetationCell State;
	State.Coordinates = Coordinates;
	State.InstanceCount = Distribution.InstanceCount;
	State.StumpCount = Distribution.StumpCount;
	State.Fuel = Distribution.Fuel;
	State.StumpFuel = Distribution.StumpFuel;

	State.Moisture = GetCellMoisture( WorldLocation, GetDefaultGrassMoisture() );
	if( const FRTPSGrassStateCell* Fire = GrassState.FindCell( Coordinates ) )
	{
		State.bBurnt = Fire->IsBurnt();
		State.BurnProgress = Fire->BurnProgress;
		const float FuelFraction = 1.0f - State.BurnProgress;
		State.Fuel *= FuelFraction;
		State.StumpFuel *= FuelFraction;
		State.bBurning = Fire->FireState == ERTPSGrassFireState::Burning;
		State.bStumpsBurning = State.bBurning && State.StumpFuel > 0.0f;
	}

	return State;
}

#pragma endregion

#pragma region Moisture

float URTPSVegetationGridSubsystem::GetDefaultGrassMoisture() const
{
	UMaterialParameterCollection* Collection = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT( "/Game/Materials/MPC_GrassInteraction.MPC_GrassInteraction" ) );
	if( Collection && Collection->GetParameterId( TEXT( "Moisture" ) ).IsValid() )
	{
		return FMath::Clamp( UKismetMaterialLibrary::GetScalarParameterValue( GetWorld(), Collection, TEXT( "Moisture" ) ), 0.0f, 1.0f );
	}
	return 1.0f;
}

float URTPSVegetationGridSubsystem::GetCellMoisture( FVector WorldLocation, float DefaultMoisture ) const
{
	const float* Override = MoistureOverrides.Find( CellCoordinates( WorldLocation ) );
	return Override ? *Override : DefaultMoisture;
}

void URTPSVegetationGridSubsystem::SetCellMoisture( FVector WorldLocation, float Moisture )
{
	MoistureOverrides.Add( CellCoordinates( WorldLocation ), FMath::Clamp( Moisture, 0.0f, 1.0f ) );
    ScheduleGrassTypeRefresh();
}

#pragma endregion

#pragma region Grass Distribution

const UMaterialInterface* URTPSVegetationGridSubsystem::GetGrassMaterial( const UInstancedStaticMeshComponent& Component )
{
	// 메쉬와 머티리얼이 지정된 경로와 일치하는지 확인하고, 일치하면 머티리얼을 반환합니다.
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if( !Mesh || Mesh->GetPathName() != GrassMeshPath )
	{
		return nullptr;
	}
	const UMaterialInterface* Material = Component.GetMaterial( 0 );
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;

	return Base && Base->GetPathName() == GrassMaterialPath ? Material : nullptr;
}

#pragma endregion

#pragma region Grid Coordinates

FIntPoint URTPSVegetationGridSubsystem::CellCoordinates(FVector WorldLocation)
{
	// 주어진 월드 위치를 기반으로 식생 셀의 좌표를 계산합니다.
	return FRTPSGrassGrid::WorldToCell( FVector2D( WorldLocation ) );
}

#pragma endregion

#pragma region Debug

void URTPSVegetationGridSubsystem::DrawCell( FVector WorldLocation, float Duration )
{
	// 주어진 월드 위치에서 식생 셀을 시각적으로 디버그합니다.
	// 셀의 상태에 따라 색상을 결정하고, 셀의 중심에 디버그 박스를 그립니다.
	// 또한, 셀의 인스턴스 수, 그루터기 수, 수분, 연료 및 연소 상태를 문자열로 표시합니다.
	const FRTPSVegetationCell Cell = GetCellAtLocation( WorldLocation );

	const FVector2D CenterXY = FRTPSGrassGrid::CellToWorldCenter( Cell.Coordinates );
	const FVector Center( CenterXY.X, CenterXY.Y, WorldLocation.Z );

	const FColor Color = Cell.bBurning ? FColor::Red : Cell.bBurnt ? FColor::Black : Cell.InstanceCount > 0
		? FMath::Lerp( FLinearColor( 1, 0.35f, 0 ), FLinearColor( 0, 0.8f, 1 ), Cell.Moisture ).ToFColor( true )
		: FColor::Silver;

	constexpr double HalfCellSize = FRTPSGrassGrid::CellSizeCm * 0.5;
	const FVector Extent( HalfCellSize, HalfCellSize, 5.0 );

	DrawDebugBox( GetWorld(), Center, Extent, Color, false, Duration );

	DrawDebugString( GetWorld(), Center + FVector( 0, 0, 15 ),
		FString::Printf( TEXT( "Grass %d  Stumps %d  Moisture %.2f  Fuel %.2f%s" ),
			Cell.InstanceCount, Cell.StumpCount, Cell.Moisture, Cell.Fuel,
			Cell.bBurning ? TEXT( "  Burning" ) : Cell.bBurnt ? TEXT( "  Burnt" ) : TEXT( "" ) ), nullptr, Color, Duration );
}

#pragma endregion

#pragma region Event Callbacks

void URTPSVegetationGridSubsystem::OnIndexUpdated(UInstancedStaticMeshComponent* Component,
	TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
	if (Component->GetWorld() != GetWorld() || Updates.IsEmpty() || !GetGrassMaterial(*Component))
	{
		return;
	}

	UpdateRootIndices(*Component, Updates);
	using EUpdate = FInstancedStaticMeshDelegates::EInstanceIndexUpdateType;
	InvalidateDistribution();

	for (const auto& Update : Updates)
	{
		if (Update.Type == EUpdate::Added)
		{
			bSpatialIndexDirty = true;
			if (AActor* Owner = Component->GetOwner())
			{
				for (UPCGComponent* PCG : TInlineComponentArray<UPCGComponent*>(Owner))
				{
					TrackPCGGrassSource(*PCG);
				}
			}
			QueueGrassRestore(Component);
			break;
		}
	}
}

#pragma endregion
