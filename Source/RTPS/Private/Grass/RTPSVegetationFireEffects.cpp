#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/DecalComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
constexpr int32 BurntTilePixels = 128;
constexpr int32 BurntMaskPixels = BurntTilePixels + 2;
constexpr double BurntTileSize = 800.0;
constexpr double BurntPixelSize = BurntTileSize / BurntTilePixels;
constexpr double BurntRootRadius = 32.0;

FIntPoint BurntTileAt(FVector2D XY)
{
	return FIntPoint(FMath::FloorToInt(XY.X / BurntTileSize), FMath::FloorToInt(XY.Y / BurntTileSize));
}
}

void URTPSVegetationGridSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (!FApp::CanEverRender() || InWorld.IsNetMode(NM_DedicatedServer))
	{
		return;
	}

	VegetationFireSystem = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire"));
#if WITH_EDITOR
	// Finish on-demand compilation before the first burning cell starts its lifetime.
	if (VegetationFireSystem && VegetationFireSystem->HasOutstandingCompilationRequests(true))
	{
		VegetationFireSystem->WaitForCompilationComplete(true, false);
	}
#endif
}

UNiagaraComponent* URTPSVegetationGridSubsystem::SpawnVegetationFire(const FVector& Location) const
{
	return VegetationFireSystem ? UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), VegetationFireSystem,
		Location, FRotator::ZeroRotator, FVector::OneVector, false, false, ENCPoolMethod::None, false) : nullptr;
}

void URTPSVegetationGridSubsystem::UpdateVisibleFireEffects()
{
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (!Player || GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	constexpr int32 MaxVisibleFireEffects = 24;
	constexpr double FireVisualRangeCm = 3500.0;
	constexpr double DistantFireRangeCm = 12000.0;
	const FVector Eye = Player->GetFocalLocation();
	TArray<FIntPoint> Visible;
	TSet<FIntPoint> Distant;
	for (const FIntPoint Coordinates : BurningCells)
	{
		const double DistanceSquared = FVector::DistSquaredXY(Eye, GetFireVisualLocation(Coordinates));
		if (DistanceSquared <= FMath::Square(FireVisualRangeCm))
		{
			Visible.Add(Coordinates);
		}
		else if (DistanceSquared <= FMath::Square(DistantFireRangeCm))
		{
			Distant.Add(Coordinates);
		}
	}
	if (Visible.Num() > MaxVisibleFireEffects)
	{
		Visible.Sort([&](FIntPoint A, FIntPoint B)
		{
			return FVector::DistSquaredXY(Eye, GetFireVisualLocation(A))
				< FVector::DistSquaredXY(Eye, GetFireVisualLocation(B));
		});
		Visible.SetNum(MaxVisibleFireEffects, EAllowShrinking::No);
	}
	TArray<FIntPoint> Existing;
	FireEffects.GenerateKeyArray(Existing);
	for (const FIntPoint Coordinates : Existing)
	{
		if (!Visible.Contains(Coordinates))
		{
			StopFireEffect(Coordinates);
		}
	}
	for (const FIntPoint Coordinates : Visible)
	{
		UpdateFireEffect(GetCellAtLocation(GetFireVisualLocation(Coordinates)));
	}
	UpdateDistantFireEffects(MoveTemp(Distant), Eye);
}

void URTPSVegetationGridSubsystem::UpdateDistantFireEffects(TSet<FIntPoint> DistantCells, const FVector& Eye)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RTPS_UpdateDistantFireEffects);
	constexpr int32 MaxDistantEffects = 8;
	constexpr int32 GroupTileSize = 8;
	const FIntPoint Neighbors[] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
	const auto TileFor = [](FIntPoint Cell)
	{
		return FIntPoint(FMath::FloorToInt(static_cast<double>(Cell.X) / GroupTileSize),
			FMath::FloorToInt(static_cast<double>(Cell.Y) / GroupTileSize));
	};
	struct FFireGroup
	{
		FIntPoint Key;
		FVector Location;
		double Scale;
	};
	TArray<FFireGroup> Groups;
	TArray<FIntPoint> Queue;
	while (!DistantCells.IsEmpty())
	{
		const FIntPoint Seed = *DistantCells.CreateConstIterator();
		const FIntPoint Tile = TileFor(Seed);
		DistantCells.Remove(Seed);
		Queue.Reset();
		Queue.Add(Seed);
		FIntPoint Key = Seed;
		FVector PositionSum = FVector::ZeroVector;
		for (int32 Index = 0; Index < Queue.Num(); ++Index)
		{
			const FIntPoint Cell = Queue[Index];
			PositionSum += GetFireVisualLocation(Cell);
			if (Cell.X < Key.X || (Cell.X == Key.X && Cell.Y < Key.Y))
			{
				Key = Cell;
			}
			for (const FIntPoint Offset : Neighbors)
			{
				const FIntPoint Neighbor = Cell + Offset;
				if (TileFor(Neighbor) == Tile && DistantCells.Remove(Neighbor) > 0)
				{
					Queue.Add(Neighbor);
				}
			}
		}
		Groups.Add({Key, PositionSum / Queue.Num(),
			FMath::Clamp(FMath::Sqrt(static_cast<double>(Queue.Num())), 1.0, 4.0)});
	}

	if (Groups.Num() > MaxDistantEffects)
	{
		Groups.Sort([&Eye](const FFireGroup& A, const FFireGroup& B)
		{
			return FVector::DistSquaredXY(Eye, A.Location) < FVector::DistSquaredXY(Eye, B.Location);
		});
		Groups.SetNum(MaxDistantEffects, EAllowShrinking::No);
	}
	for (auto It = DistantFireEffects.CreateIterator(); It; ++It)
	{
		if (!Groups.ContainsByPredicate([&It](const FFireGroup& Group) { return Group.Key == It.Key(); }))
		{
			if (UNiagaraComponent* Effect = It.Value().Get())
			{
				Effect->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}
	for (const FFireGroup& Group : Groups)
	{
		UNiagaraComponent* Effect = DistantFireEffects.FindRef(Group.Key).Get();
		if (!Effect)
		{
			Effect = SpawnVegetationFire(Group.Location);
			if (!Effect)
			{
				continue;
			}
			Effect->ComponentTags.Add(TEXT("DistantVegetationFire"));
			Effect->SetEmitterEnable(TEXT("Embers"), false);
			Effect->SetVariableFloat(TEXT("User.FireIntensity"), 0.4f);
			DistantFireEffects.Add(Group.Key, Effect);
		}
		Effect->SetWorldLocation(Group.Location);
		Effect->SetWorldScale3D(FVector(Group.Scale, Group.Scale, FMath::Sqrt(Group.Scale)));
		if (!Effect->IsActive())
		{
			Effect->Activate();
		}
	}
}

FVector URTPSVegetationGridSubsystem::GetFireVisualLocation(FIntPoint Coordinates) const
{
	return FVector((Coordinates.X + 0.5) * VegetationCellSizeCm,
		(Coordinates.Y + 0.5) * VegetationCellSizeCm, Cells.FindChecked(Coordinates).GroundZ);
}

void URTPSVegetationGridSubsystem::UpdateFireEffect(const FRTPSVegetationCell& Cell)
{
	UWorld* World = GetWorld();
	if (World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	UNiagaraComponent* Effect = FireEffects.FindRef(Cell.Coordinates).Get();
	if (!Effect)
	{
		Effect = SpawnVegetationFire(GetFireVisualLocation(Cell.Coordinates));
		if (!Effect)
		{
			return;
		}
		FireEffects.Add(Cell.Coordinates, Effect);
	}

	const float Density = FMath::Min(Cell.Fuel / 32.0f, 1.0f);
	const float MoistureAttenuation = FMath::Max(1.0f - Cell.Moisture, 0.25f);
	const float Intensity = Density * (1.0f - Cell.BurnProgress) * MoistureAttenuation;
	Effect->SetVariableFloat(TEXT("User.FireIntensity"), Intensity);
	Effect->SetVariableVec3(TEXT("User.WindVelocity"), 110.0 * GetFireWind());
	if (!Effect->IsActive())
	{
		Effect->Activate();
	}
}

FVector URTPSVegetationGridSubsystem::GetFireWind() const
{
	auto* Collection = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Materials/MPC_Wind.MPC_Wind"));
	if (!Collection)
	{
		return FVector::ZeroVector;
	}

	const FLinearColor Heading = UKismetMaterialLibrary::GetVectorParameterValue(
		GetWorld(), Collection, TEXT("WindDirection"));
	const float Strength = UKismetMaterialLibrary::GetScalarParameterValue(
		GetWorld(), Collection, TEXT("WindStrength"));
	return FVector(Heading.R, Heading.G, 0.0).GetSafeNormal() * FMath::Max(Strength, 0.0f);
}

void URTPSVegetationGridSubsystem::StopFireEffect(FIntPoint Coordinates)
{
	TWeakObjectPtr<UNiagaraComponent> Effect;
	if (FireEffects.RemoveAndCopyValue(Coordinates, Effect) && Effect.IsValid())
	{
		Effect->DestroyComponent();
	}
}

void URTPSVegetationGridSubsystem::StampBurntGround(FVector Root)
{
	if (GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	const FVector2D XY(Root.X, Root.Y);
	// Stamp across tile edges, including the texture's one-texel filtering border.
	const FVector2D Extent(BurntRootRadius + BurntPixelSize);
	const FIntPoint First = BurntTileAt(XY - Extent);
	const FIntPoint Last = BurntTileAt(XY + Extent);
	for (int32 Y = First.Y; Y <= Last.Y; ++Y)
	{
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			const FIntPoint Key(X, Y);
			const FVector2D TileOrigin(X * BurntTileSize, Y * BurntTileSize);
			const FVector2D Center = (XY - TileOrigin) / BurntPixelSize + FVector2D(0.5);
			const double Radius = BurntRootRadius / BurntPixelSize;
			const int32 MinX = FMath::Max(0, FMath::FloorToInt(Center.X - Radius));
			const int32 MinY = FMath::Max(0, FMath::FloorToInt(Center.Y - Radius));
			const int32 MaxX = FMath::Min(BurntMaskPixels - 1, FMath::CeilToInt(Center.X + Radius));
			const int32 MaxY = FMath::Min(BurntMaskPixels - 1, FMath::CeilToInt(Center.Y + Radius));

			FBurntGroundTile* Tile = nullptr;
			bool bChanged = false;
			for (int32 Row = MinY; Row <= MaxY; ++Row)
			{
				for (int32 Column = MinX; Column <= MaxX; ++Column)
				{
					const double Distance = FVector2D::Distance(FVector2D(Column, Row), Center);
					const uint8 Coverage = static_cast<uint8>(FMath::RoundToInt(
						255.0 * (1.0 - FMath::SmoothStep(Radius * 0.35, Radius, Distance))));
					if (Coverage == 0)
					{
						continue;
					}
					if (!Tile)
					{
						Tile = &BurntGroundTiles.FindOrAdd(Key);
						if (Tile->Pixels.IsEmpty())
						{
							Tile->Pixels.Init(FColor::Black, BurntMaskPixels * BurntMaskPixels);
						}
					}
					FColor& Pixel = Tile->Pixels[Row * BurntMaskPixels + Column];
					if (Coverage > Pixel.R)
					{
						Pixel = FColor(Coverage, Coverage, Coverage);
						bChanged = true;
					}
				}
			}
			if (bChanged)
			{
				Tile->MinZ = FMath::Min(Tile->MinZ, Root.Z);
				Tile->MaxZ = FMath::Max(Tile->MaxZ, Root.Z);
				DirtyBurntGroundTiles.Add(Key);
			}
		}
	}
}

void URTPSVegetationGridSubsystem::UpdateBurntGroundMasks()
{
	if (DirtyBurntGroundTiles.IsEmpty())
	{
		return;
	}

	auto* Material = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Materials/VegetationFire/M_BurntGround.M_BurntGround"));
	if (!Material)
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

		UTexture2D* Texture = UTexture2D::CreateTransient(BurntMaskPixels, BurntMaskPixels,
			PF_B8G8R8A8, NAME_None, TConstArrayView64<uint8>(Bytes, ByteCount));
		if (!Texture)
		{
			continue;
		}
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->Filter = TF_Bilinear;
		Texture->NeverStream = true;
		Texture->UpdateResource();
		UDecalComponent* Decal = UGameplayStatics::SpawnDecalAtLocation(
			GetWorld(), Material, Size, Location, FRotator(-90.0, 0.0, 0.0));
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
