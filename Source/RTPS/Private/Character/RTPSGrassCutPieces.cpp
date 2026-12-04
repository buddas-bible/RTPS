#include "Character/RTPSCharacterPlayer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraFunctionLibrary.h"

void ARTPSCharacterPlayer::SpawnGrassCutPieces()
{
	if (!GrassCutPiecesEffect || LastGrassCut.IsEmpty() || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	UMaterialParameterCollection* MoistureParameters = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Materials/MPC_GrassInteraction.MPC_GrassInteraction"));
	static const FName MoistureName(TEXT("Moisture"));
	static const FName DryTintName(TEXT("DryTint"));
	float DefaultMoisture = 1.0f;
	FLinearColor DryTint = FLinearColor::White;
	if (MoistureParameters && MoistureParameters->GetParameterId(MoistureName).IsValid()
		&& MoistureParameters->GetParameterId(DryTintName).IsValid())
	{
		DefaultMoisture = FMath::Clamp(UKismetMaterialLibrary::GetScalarParameterValue(this, MoistureParameters, MoistureName), 0.0f, 1.0f);
		DryTint = UKismetMaterialLibrary::GetVectorParameterValue(this, MoistureParameters, DryTintName);
		DryTint.A = 1.0f;
	}
	const URTPSVegetationGridSubsystem* Grid = GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>();

	TArray<FVector> Roots;
	TArray<FVector4> Midpoints;
	TArray<FVector4> Endpoints;
	TArray<FVector4> WidthAxes;
	TArray<FLinearColor> BaseColors;
	TArray<FVector4> TipColors;
	for (const FRTPSGrassCutPiece& Piece : LastGrassCut)
	{
		const UInstancedStaticMeshComponent* Source = Piece.Component.Get();
		const UMaterialInterface* Material = Source ? Source->GetMaterial(0) : nullptr;
		if (!Material)
		{
			continue;
		}

		FLinearColor BaseColor = FLinearColor::Black;
		FLinearColor TipColor = FLinearColor::Black;
		Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Grass Color2")), BaseColor);
		Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Grass Color3")), TipColor);
		const float Moisture = Grid->GetCellMoisture(Piece.SourceTransform.GetLocation(), DefaultMoisture);
		const FLinearColor Tint = FMath::Lerp(DryTint, FLinearColor::White, Moisture);
		BaseColor *= Tint;
		TipColor *= Tint;
		float Width = 0.0f;
		Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Width")), Width);

		const FVector Root = Piece.Tip[0];
		const FVector Across = Piece.SourceTransform.TransformVector(FVector::RightVector * Width);
		Roots.Add(Root);
		Midpoints.Emplace(Piece.Tip[1] - Root, Piece.CutT);
		Endpoints.Emplace(Piece.Tip[2] - Root, 0.0);
		// The fourth channel travels with this particle for its entire lifetime.
		WidthAxes.Emplace(Across, Moisture);
		BaseColors.Add(BaseColor);
		TipColors.Emplace(TipColor.R, TipColor.G, TipColor.B, TipColor.A);
	}

	if (Roots.IsEmpty())
	{
		return;
	}

	UNiagaraComponent* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, GrassCutPiecesEffect,
		GetActorLocation(), FRotator::ZeroRotator, FVector::OneVector, true, false);
	if (!Effect)
	{
		return;
	}

	using FArrays = UNiagaraDataInterfaceArrayFunctionLibrary;
	Effect->SetVariableInt(TEXT("User.PieceCount"), Roots.Num());
	FArrays::SetNiagaraArrayPosition(Effect, TEXT("User.Roots"), Roots);
	FArrays::SetNiagaraArrayVector4(Effect, TEXT("User.Midpoints"), Midpoints);
	FArrays::SetNiagaraArrayVector4(Effect, TEXT("User.Endpoints"), Endpoints);
	FArrays::SetNiagaraArrayVector4(Effect, TEXT("User.WidthAxes"), WidthAxes);
	FArrays::SetNiagaraArrayColor(Effect, TEXT("User.BaseColors"), BaseColors);
	FArrays::SetNiagaraArrayVector4(Effect, TEXT("User.TipColors"), TipColors);
	Effect->Activate();
}
