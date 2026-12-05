#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

void URTPSVegetationGridSubsystem::UpdateVisibleFireEffects()
{
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (!Player || GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	constexpr int32 MaxVisibleFireEffects = 24;
	constexpr double FireVisualRangeCm = 3500.0;
	const FVector Eye = Player->GetFocalLocation();
	TArray<FIntPoint> Visible;
	for (const FIntPoint Coordinates : BurningCells)
	{
		if (FVector::DistSquaredXY(Eye, GetFireVisualLocation(Coordinates)) <= FMath::Square(FireVisualRangeCm))
		{
			Visible.Add(Coordinates);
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
		auto* System = LoadObject<UNiagaraSystem>(
			nullptr, TEXT("/Game/Materials/VegetationFire/NS_VegetationFire.NS_VegetationFire"));
		if (!System)
		{
			return;
		}
		Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System,
			GetFireVisualLocation(Cell.Coordinates), FRotator::ZeroRotator, FVector::OneVector,
			false, false, ENCPoolMethod::None, false);
		if (!Effect)
		{
			return;
		}
		FireEffects.Add(Cell.Coordinates, Effect);
	}

	FVector WindVelocity = FVector::ZeroVector;
	if (auto* Wind = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Materials/MPC_Wind.MPC_Wind")))
	{
		const FLinearColor Heading = UKismetMaterialLibrary::GetVectorParameterValue(World, Wind, TEXT("WindDirection"));
		const float Strength = UKismetMaterialLibrary::GetScalarParameterValue(World, Wind, TEXT("WindStrength"));
		WindVelocity = FVector(Heading.R, Heading.G, 0.0).GetSafeNormal() * (110.0 * FMath::Max(Strength, 0.0f));
	}
	const float Density = FMath::Min(Cell.Fuel / 32.0f, 1.0f);
	const float Intensity = Density * (1.0f - Cell.BurnProgress) * (1.0f - Cell.Moisture);
	Effect->SetVariableFloat(TEXT("User.FireIntensity"), Intensity);
	Effect->SetVariableVec3(TEXT("User.WindVelocity"), WindVelocity);
	if (!Effect->IsActive())
	{
		Effect->Activate();
	}
}

void URTPSVegetationGridSubsystem::StopFireEffect(FIntPoint Coordinates)
{
	TWeakObjectPtr<UNiagaraComponent> Effect;
	if (FireEffects.RemoveAndCopyValue(Coordinates, Effect) && Effect.IsValid())
	{
		Effect->DestroyComponent();
	}
}

void URTPSVegetationGridSubsystem::SpawnBurntGround(FIntPoint Coordinates)
{
	UWorld* World = GetWorld();
	if (World->GetNetMode() != NM_DedicatedServer)
	{
		if (auto* Material = LoadObject<UMaterialInterface>(
			nullptr, TEXT("/Game/Materials/VegetationFire/M_BurntGround.M_BurntGround")))
		{
			UGameplayStatics::SpawnDecalAtLocation(World, Material,
				FVector(35.0, VegetationCellSizeCm * 0.5, VegetationCellSizeCm * 0.5),
				GetFireVisualLocation(Coordinates), FRotator(-90.0, 0.0, 0.0));
		}
	}
}
