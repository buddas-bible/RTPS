#include "Character/RTPSCharacterPlayer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraFunctionLibrary.h"

void ARTPSCharacterPlayer::SpawnGrassCutPieces()
{
	if (!GrassCutPiecesEffect || LastGrassCut.IsEmpty() || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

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
		float Width = 0.0f;
		Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Width")), Width);

		const FVector Root = Piece.Tip[0];
		const FVector Across = Piece.SourceTransform.TransformVector(FVector::RightVector * Width);
		Roots.Add(Root);
		Midpoints.Emplace(Piece.Tip[1] - Root, Piece.CutT);
		Endpoints.Emplace(Piece.Tip[2] - Root, 0.0);
		WidthAxes.Emplace(Across, 0.0);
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
