#include "Grass/RTPSGrassCut.h"
#include "GameFramework/Actor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraFunctionLibrary.h"

int32 RTPSGrassCut::Spawn(AActor& Owner, UNiagaraSystem* GrassCutPiecesEffect, TConstArrayView<FRTPSGrassCutPiece> LastGrassCut)
{
	if (!GrassCutPiecesEffect || LastGrassCut.IsEmpty() || Owner.GetNetMode() == NM_DedicatedServer)
	{
		return 0;
	}

	UMaterialParameterCollection* MoistureParameters = FindObject<UMaterialParameterCollection>(
		nullptr, TEXT("/Game/Materials/MPC_GrassInteraction.MPC_GrassInteraction"));
	static const FName DryTintName(TEXT("DryTint"));
	FLinearColor DryTint = FLinearColor::White;
	if (MoistureParameters && MoistureParameters->GetParameterId(DryTintName).IsValid())
	{
		DryTint = UKismetMaterialLibrary::GetVectorParameterValue(&Owner, MoistureParameters, DryTintName);
		DryTint.A = 1.0f;
	}

	TArray<FVector> Roots;
	TArray<FVector4> Midpoints;
	TArray<FVector4> Endpoints;
	TArray<FVector4> WidthAxes;
	TArray<FLinearColor> BaseColors;
	TArray<FVector4> TipColors;
	constexpr int32 MaxRenderedCutPieces = 1024;
	const int32 RenderedCount = FMath::Min(LastGrassCut.Num(), MaxRenderedCutPieces);
	for (int32 Index = 0; Index < RenderedCount; ++Index)
	{
		const int32 SourceIndex = static_cast<int64>(Index) * LastGrassCut.Num() / RenderedCount;
		const FRTPSGrassCutPiece& Piece = LastGrassCut[SourceIndex];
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
		const float Moisture = Piece.Moisture;
		const FLinearColor Tint = FMath::Lerp(DryTint, FLinearColor::White, Moisture);
		BaseColor *= Tint;
		TipColor *= Tint;
		float Width = 0.0f;
		Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Width")), Width);

		const FVector Root = Piece.Tip[0];
		const FVector Across = Piece.SourceTransform.TransformVector(FVector::RightVector * Width);
		Roots.Add(Root);
		Midpoints.Emplace(Piece.Tip[1] - Root, Piece.CutT);
		// The endpoint's fourth channel carries fuel. Positive values inherit active fire.
		Endpoints.Emplace(Piece.Tip[2] - Root, Piece.bIgnited ? Piece.Fuel : -Piece.Fuel);
		// The fourth channel travels with this particle for its entire lifetime.
		WidthAxes.Emplace(Across, Moisture);
		BaseColors.Add(BaseColor);
		TipColors.Emplace(TipColor.R, TipColor.G, TipColor.B, TipColor.A);
	}

	if (Roots.IsEmpty())
	{
		return 0;
	}

	UNiagaraComponent* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(&Owner, GrassCutPiecesEffect,
		Owner.GetActorLocation(), FRotator::ZeroRotator, FVector::OneVector, true, false);
	if (!Effect)
	{
		return 0;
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
	return Roots.Num();
}
