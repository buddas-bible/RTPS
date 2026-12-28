#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/DecalComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Grass/RTPSGrassFireEffects.h"
#include "Grass/RTPSGrassLandscapeData.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/App.h"
#include "NiagaraSystem.h"
#include "PCGComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

namespace
{
constexpr int32 BurntTilePixels = 128;
constexpr int32 BurntMaskPixels = BurntTilePixels + 2;
constexpr double BurntTileSize = 800.0;
constexpr double BurntPixelSize = BurntTileSize / BurntTilePixels;
constexpr double BurntInnerHalfSize = 23.0;
constexpr double BurntEdgeRadius = 43.0;
constexpr double BurntEdgeVariation = 5.0;
constexpr double BurntStampRadius = BurntInnerHalfSize + BurntEdgeRadius + BurntEdgeVariation;

// 주어진 좌표에서 탄 흔적 타일의 좌표를 계산하여 반환
FIntPoint BurntTileAt(FVector2D XY)
{
	return FIntPoint(FMath::FloorToInt(XY.X / BurntTileSize), FMath::FloorToInt(XY.Y / BurntTileSize));
}
}

// 월드가 시작될 때 호출되는 함수
// 화재 효과를 위한 Niagara 시스템을 로드하고, 필요 시 컴파일을 완료
void URTPSVegetationGridSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	for (ARTPSGrassLandscapeData* Data : TActorRange<ARTPSGrassLandscapeData>(&InWorld))
	{
		AddLandscapeGrassData(*Data);
	}
	for (UPCGComponent* PCG : TObjectRange<UPCGComponent>())
	{
		if (IsValid(PCG) && PCG->GetWorld() == &InWorld)
		{
			if (!LandscapeGrassSources.IsEmpty() && PCGGrassSources.Contains(PCG)
				&& PCG->bGenerated && !PCG->IsGenerating() && !PCG->IsCleaningUp())
			{
				RefreshPCGGrassSource(PCG);
			}
			else
			{
				TrackPCGGrassSource(*PCG);
			}
		}
	}
	if (!FApp::CanEverRender() || InWorld.IsNetMode(NM_DedicatedServer))
	{
		return;
	}

	// 화재 효과를 위한 Niagara 시스템을 로드합니다.
	GrassFireEffectManager.SetVisualMode(ERTPSGrassFireVisualMode::ScaledFlameSize);
	VegetationFireSystem = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire"));
	// Resolve the decal shader alongside the flame system, before the first fire tick.
	BurntGroundMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Materials/VegetationFire/M_BurntGround.M_BurntGround"));
#if WITH_EDITOR
	// Finish on-demand compilation before the first burning cell starts its lifetime.
	if (VegetationFireSystem && VegetationFireSystem->HasOutstandingCompilationRequests(true))
	{
		VegetationFireSystem->WaitForCompilationComplete(true, false);
	}
#endif
}

void URTPSVegetationGridSubsystem::UpdateVisibleFireEffects(const FVector& WorldWind)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RTPS_UpdateVisibleFireEffects);
	UWorld* World = GetWorld();
	const APlayerController* Player = World->GetFirstPlayerController();
	if (!FApp::CanEverRender() || !Player || World->IsNetMode(NM_DedicatedServer) || !VegetationFireSystem)
	{
		GrassFireEffectManager.Clear();
		return;
	}

	FRTPSGrassFireEffectSelection Selection;
	FRTPSGrassFireEffects::SelectEffects(GrassMap, GrassFire, Player->GetFocalLocation(), Selection);
	for (FRTPSGrassFireEffectCell& Effect : Selection.NearEffects)
	{
		const FRTPSVegetationCell Cell = GetCellAtLocation(Effect.Location);
		const float Density = FMath::Min(Cell.Fuel / 32.0f, 1.0f);
		const float MoistureAttenuation = FMath::Max(1.0f - Cell.Moisture, 0.25f);
		Effect.IntensityScale = Density * MoistureAttenuation;
	}

	GrassFireEffectManager.SetWindVelocity(110.0 * WorldWind);
	GrassFireEffectManager.Update(*World, VegetationFireSystem, VegetationFireSystem, Selection);
}

FVector URTPSVegetationGridSubsystem::GetBurntGroundStampLocation(FIntPoint Coordinates) const
{
	const FVector2D Center = FRTPSGrassGrid::CellToWorldCenter( Coordinates );
	const double GroundZ = GrassMap.FindCell( Coordinates )->GroundZ;

	return FVector( Center.X, Center.Y, GroundZ );
}

// 바람의 방향과 세기를 가져와 벡터로 변환하여 반환
FVector URTPSVegetationGridSubsystem::GetFireWind() const
{
	// 바람의 방향과 세기를 MPC에서 가져옴
	auto* Collection = FindObject<UMaterialParameterCollection>( nullptr, TEXT( "/Game/Materials/MPC_Wind.MPC_Wind" ) );
	if (!Collection)
	{
		return FVector::ZeroVector;
	}

	// MPC에서 바람의 방향과 세기를 가져와 벡터로 변환
	const FLinearColor Heading = UKismetMaterialLibrary::GetVectorParameterValue( GetWorld(), Collection, TEXT( "WindDirection" ) );
	const float Strength = UKismetMaterialLibrary::GetScalarParameterValue( GetWorld(), Collection, TEXT( "WindStrength" ) );

	// 바람의 방향과 세기를 기반으로 바람 벡터를 계산하여 반환
	return FVector(Heading.R, Heading.G, 0.0).GetSafeNormal() * FMath::Max(Strength, 0.0f);
}

void URTPSVegetationGridSubsystem::StampBurntGround(FVector Center, const FRTPSGrassStateCell& State, float PreviousProgress)
{
	if (!FApp::CanEverRender() || GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	// Add only this update's contribution so neighboring cells blend without reapplying old scorch.
	const double Strength = (State.IgnitionType == ERTPSGrassType::Dry ? 1.0 : 0.52) *
		(FMath::SmoothStep(0.0f, 1.0f, State.BurnProgress) - FMath::SmoothStep(0.0f, 1.0f, PreviousProgress));
	const FVector2D XY(Center);
	// Stamp across tile edges, including the texture's one-texel filtering border.
	const FVector2D Extent(BurntStampRadius + BurntPixelSize);
	const FIntPoint First = BurntTileAt(XY - Extent);
	const FIntPoint Last = BurntTileAt(XY + Extent);
	for (int32 Y = First.Y; Y <= Last.Y; ++Y)
	{
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			const FIntPoint Key(X, Y);
			const FVector2D TileOrigin(X * BurntTileSize, Y * BurntTileSize);
			const FVector2D PixelCenter = (XY - TileOrigin) / BurntPixelSize + FVector2D(0.5);
			const double Radius = BurntStampRadius / BurntPixelSize;
			const int32 MinX = FMath::Max(0, FMath::FloorToInt(PixelCenter.X - Radius));
			const int32 MinY = FMath::Max(0, FMath::FloorToInt(PixelCenter.Y - Radius));
			const int32 MaxX = FMath::Min(BurntMaskPixels - 1, FMath::CeilToInt(PixelCenter.X + Radius));
			const int32 MaxY = FMath::Min(BurntMaskPixels - 1, FMath::CeilToInt(PixelCenter.Y + Radius));

			FBurntGroundTile* Tile = nullptr;
			bool bChanged = false;
			for (int32 Row = MinY; Row <= MaxY; ++Row)
			{
				for (int32 Column = MinX; Column <= MaxX; ++Column)
				{
					const FVector2D Position = TileOrigin + (FVector2D(Column, Row) - FVector2D(0.5)) * BurntPixelSize;
					const FVector2D Offset = Position - XY;
					const FVector2D Corner(FMath::Max(0.0, FMath::Abs(Offset.X) - BurntInnerHalfSize),
						FMath::Max(0.0, FMath::Abs(Offset.Y) - BurntInnerHalfSize));
					const double Variation = BurntEdgeVariation *
						(0.65 * FMath::Sin(Position.X * 0.116 + Position.Y * 0.057) +
						 0.35 * FMath::Sin(Position.X * 0.071 - Position.Y * 0.173));
					const double Edge = 1.0 - FMath::SmoothStep(5.0, BurntEdgeRadius, Corner.Size() + Variation);
					const double FromIgnition = FMath::SmoothStep(8.0, 76.0, FVector2D::Distance(Position, State.IgnitionXY));
					const float Added = static_cast<float>(Strength * Edge * (1.0 - 0.45 * FromIgnition));
					if (Added <= 0.0f)
					{
						continue;
					}
					if (!Tile)
					{
						Tile = &BurntGroundTiles.FindOrAdd(Key);
						if (Tile->Pixels.IsEmpty())
						{
							Tile->Pixels.Init(FColor::Black, BurntMaskPixels * BurntMaskPixels);
							Tile->Coverage.Init(0.0f, BurntMaskPixels * BurntMaskPixels);
						}
					}
					const int32 PixelIndex = Row * BurntMaskPixels + Column;
					float& Accumulated = Tile->Coverage[PixelIndex];
					Accumulated = FMath::Min(1.0f, Accumulated + Added);
					const uint8 Coverage = static_cast<uint8>(FMath::RoundToInt(255.0f * Accumulated));
					FColor& Pixel = Tile->Pixels[PixelIndex];
					if (Coverage != Pixel.R)
					{
						Pixel = FColor(Coverage, Coverage, Coverage);
						bChanged = true;
					}
				}
			}
			if (bChanged)
			{
				Tile->MinZ = FMath::Min(Tile->MinZ, Center.Z);
				Tile->MaxZ = FMath::Max(Tile->MaxZ, Center.Z);
				DirtyBurntGroundTiles.Add(Key);
			}
		}
	}
}

//
float URTPSVegetationGridSubsystem::SampleBurntGround(FVector WorldLocation) const
{
	const FVector2D XY(WorldLocation);
	const FIntPoint Key = BurntTileAt(XY);
	const FBurntGroundTile* Tile = BurntGroundTiles.Find(Key);
	if (!Tile)
	{
		return 0.0f;
	}
	const FVector2D Pixel = (XY - FVector2D(Key.X * BurntTileSize, Key.Y * BurntTileSize)) / BurntPixelSize + FVector2D(0.5);
	const int32 X = FMath::FloorToInt(Pixel.X);
	const int32 Y = FMath::FloorToInt(Pixel.Y);
	const auto Read = [Tile](int32 Column, int32 Row) { return static_cast<float>(Tile->Pixels[Row * BurntMaskPixels + Column].R); };
	const float U = static_cast<float>(Pixel.X - X);
	const float V = static_cast<float>(Pixel.Y - Y);
	return FMath::Lerp(FMath::Lerp(Read(X, Y), Read(X + 1, Y), U),
		FMath::Lerp(Read(X, Y + 1), Read(X + 1, Y + 1), U), V) / 255.0f;
}

void URTPSVegetationGridSubsystem::UpdateBurntGroundMasks()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RTPS_UpdateBurntGroundMasks);
	if (DirtyBurntGroundTiles.IsEmpty() || !BurntGroundMaterial)
	{
		return;
	}

	for (const FIntPoint Key : DirtyBurntGroundTiles)
	{
		FBurntGroundTile& Tile = BurntGroundTiles.FindChecked(Key);
		const FVector Origin(Key.X * BurntTileSize, Key.Y * BurntTileSize, 0.0);
		const FVector Location = Origin + FVector(BurntTileSize * 0.5, BurntTileSize * 0.5,
			(Tile.MinZ + Tile.MaxZ) * 0.5);
		const FVector Size((Tile.MaxZ - Tile.MinZ) * 0.5 + 75.0, BurntTileSize * 0.5, BurntTileSize * 0.5);
		const int32 ByteCount = Tile.Pixels.Num() * sizeof(FColor);
		const uint8* Bytes = reinterpret_cast<const uint8*>(Tile.Pixels.GetData());
		if (UTexture2D* Texture = Tile.Texture.Get(); Texture && Tile.Decal.IsValid())
		{
			static const FUpdateTextureRegion2D Region(0, 0, 0, 0, BurntMaskPixels, BurntMaskPixels);
			uint8* Upload = new uint8[ByteCount];
			FMemory::Memcpy(Upload, Bytes, ByteCount);
			Texture->UpdateTextureRegions(0, 1, &Region, BurntMaskPixels * sizeof(FColor), sizeof(FColor),
				Upload, [](uint8* Data, const FUpdateTextureRegion2D*) { delete[] Data; });

			UDecalComponent* Decal = Tile.Decal.Get();
			Decal->SetWorldLocation(Location);
			if (Decal->DecalSize != Size)
			{
				Decal->DecalSize = Size;
				Decal->MarkRenderStateDirty();
			}
			continue;
		}

		// In UE 5.8 passing pixels to CreateTransient already calls UpdateResource.
		// Fill the allocated mip first so sampler setup needs just one resource init.
		UTexture2D* Texture = UTexture2D::CreateTransient(BurntMaskPixels, BurntMaskPixels, PF_B8G8R8A8);
		if (!Texture)
		{
			continue;
		}
		auto& Mip = Texture->GetPlatformData()->Mips[0].BulkData;
		check(Mip.GetBulkDataSize() == ByteCount);
		FMemory::Memcpy(Mip.Lock(LOCK_READ_WRITE), Bytes, ByteCount);
		Mip.Unlock();
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->Filter = TF_Bilinear;
		Texture->NeverStream = true;
		Texture->UpdateResource();
		UDecalComponent* Decal = UGameplayStatics::SpawnDecalAtLocation(
			GetWorld(), BurntGroundMaterial, Size, Location, FRotator(-90.0, 0.0, 0.0));
		if (Decal)
		{
			UMaterialInstanceDynamic* Instance = Decal->CreateDynamicMaterialInstance();
			Instance->SetTextureParameterValue(TEXT("BurntMask"), Texture);
			Instance->SetVectorParameterValue(TEXT("BurntMaskOrigin"),
				FLinearColor(static_cast<float>(Origin.X), static_cast<float>(Origin.Y), 0.0f, 0.0f));
			Tile.Texture = Texture;
			Tile.Decal = Decal;
		}
	}
	DirtyBurntGroundTiles.Reset();
}
