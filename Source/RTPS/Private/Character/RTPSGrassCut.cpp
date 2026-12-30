#include "Grass/RTPSGrassCut.h"
#include "Character/RTPSCharacterPlayer.h"
#include "Grass/RTPSGrassStumpSubsystem.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GlobalRenderResources.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Grass/RTPSVegetationGridSubsystem.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr TCHAR GrassInteraction[] = TEXT("/Game/Materials/MPC_GrassInteraction.MPC_GrassInteraction");
constexpr double CentimetersPerBladeUnit = 100.0;

struct FGrassQuadratic
{
	FVector P0;
	FVector P1;
	FVector P2;

	FVector At(double T) const
	{
		const double S = 1.0 - T;
		return S * S * P0 + 2.0 * S * T * P1 + T * T * P2;
	}

	void Split(double T, FGrassQuadratic& Stump, FGrassQuadratic& Tip) const
	{
		const FVector Left = FMath::Lerp(P0, P1, T);
		const FVector Right = FMath::Lerp(P1, P2, T);
		const FVector Joint = FMath::Lerp(Left, Right, T);
		Stump = {P0, Left, Joint};
		Tip = {Joint, Right, P2};
	}
};

TSharedPtr<FJsonValue> JsonVector(const FVector& Point)
{
	return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{
		MakeShared<FJsonValueNumber>(Point.X), MakeShared<FJsonValueNumber>(Point.Y), MakeShared<FJsonValueNumber>(Point.Z)});
}

TArray<TSharedPtr<FJsonValue>> JsonCurve(const FGrassQuadratic& Curve)
{
	return {JsonVector(Curve.P0), JsonVector(Curve.P1), JsonVector(Curve.P2)};
}

float GetMaterialValue(const UMaterialInterface& Material, FName Parameter)
{
	float Value = 0;
	Material.GetScalarParameterValue(FMaterialParameterInfo(Parameter), Value);
	return Value;
}

struct FGrassShape
{
	double MidMin;
	double MidMax;
	double CurveMin;
	double CurveMax;
	double Height;
	double CutHeight;

	explicit FGrassShape(const UMaterialInterface& Material)
		: MidMin(GetMaterialValue(Material, TEXT("Mid Point Min")))
		, MidMax(GetMaterialValue(Material, TEXT("Mid Point Max")))
		, CurveMin(GetMaterialValue(Material, TEXT("Curve Min")))
		, CurveMax(GetMaterialValue(Material, TEXT("Curve Max")))
		, Height(GetMaterialValue(Material, TEXT("Grass Height")))
		, CutHeight(GetMaterialValue(Material, TEXT("CutHeight")))
	{
	}

	bool GetRestCurve(const UInstancedStaticMeshComponent& Component, int32 Index,
		const FTransform& Transform, FGrassQuadratic& Curve, double& CutT) const
	{
		if (Height <= 0.0 || CutHeight <= 0.0)
		{
			return false;
		}

		const int32 DataOffset = Index * Component.NumCustomDataFloats;
		const auto CustomData = [&Component, DataOffset](int32 Channel)
		{
			const int32 Offset = DataOffset + Channel;
			return Channel < Component.NumCustomDataFloats && Component.PerInstanceSMCustomData.IsValidIndex(Offset)
				? static_cast<double>(Component.PerInstanceSMCustomData[Offset]) : 0.0;
		};

		// M_Grass3 uses channel 0 for RestP1.X and channel 1 for RestP1.Y.
		const FVector Mid(FMath::Lerp(MidMin, MidMax, CustomData(0)), 0.0,
			FMath::Lerp(CurveMin, CurveMax, CustomData(1)));
		const FVector Tip(Height, 0.0, 0.0);
		// Match M_Grass3's unbent reference pose. The curve is in mesh space.
		// TransformPosition applies the instance scale once, on each local axis.
		const double Chord = Tip.Size();
		const double Polygon = Mid.Size() + FVector::Distance(Mid, Tip);
		const double RestLength = FMath::Max((Chord + 2.0 * Polygon) / 3.0, 1.e-6);
		const double Units = CentimetersPerBladeUnit / RestLength;
		Curve = {Transform.GetLocation(), Transform.TransformPosition(Mid * Units),
			Transform.TransformPosition(Tip * Units)};
		const double RestTipDistance = FVector::Distance(Curve.P0, Curve.P2);
		if (RestTipDistance <= CutHeight) return false;
		CutT = CutHeight / RestTipDistance;
		return FMath::IsFinite(CutT);
	}
};

// Use the same swept spheres for targets and vegetation. The collision proxy of a
// blade of grass is the upright interval at its root, before wind displacement.
bool TouchesLeaf(const FGrassQuadratic& Curve, TConstArrayView<FRTPSBladePath> Path)
{
	const FVector Top(Curve.P0.X, Curve.P0.Y, Curve.P2.Z);
	for (const auto& Sweep : Path)
	{
		FVector WeaponPoint, LeafPoint;
		FMath::SegmentDistToSegmentSafe(Sweep.Start, Sweep.End, Curve.P0, Top, WeaponPoint, LeafPoint);
		if (FVector::DistSquared(WeaponPoint, LeafPoint) <= FMath::Square(Sweep.Radius)) return true;
	}
	return false;
}

void MarkRoots(AActor& Owner, TConstArrayView<FRTPSGrassCutPiece> Pieces)
{
	auto* Interaction = FindObject<UMaterialParameterCollection>(nullptr, GrassInteraction);
	auto* Target = FindObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Materials/RT_GrassCut.RT_GrassCut"));
	if (!Interaction || !Target || !FApp::CanEverRender()) return;
	const auto Origin = UKismetMaterialLibrary::GetVectorParameterValue(&Owner, Interaction, TEXT("CutMapOrigin"));
	const float Span = UKismetMaterialLibrary::GetScalarParameterValue(&Owner, Interaction, TEXT("CutMapSize"));
	if (Span <= 0) return;
	UCanvas* Canvas = nullptr;
	FVector2D Size;
	FDrawToRenderTargetContext Context;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(&Owner, Target, Canvas, Size, Context);
	if (!Canvas) return;
	FCanvasTileItem Pixel(FVector2D::ZeroVector, GWhiteTexture, FVector2D(1,1), FLinearColor::White);
	Pixel.BlendMode = SE_BLEND_Opaque;
	for (const auto& Piece : Pieces)
	{
		const FVector2D XY = (FVector2D(Piece.Stump[0]) - FVector2D(Origin.R, Origin.G)) * Size / Span;
		if (XY.X >= 0 && XY.Y >= 0 && XY.X < Size.X && XY.Y < Size.Y)
			Canvas->DrawItem(Pixel, FMath::FloorToInt(XY.X), FMath::FloorToInt(XY.Y));
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(&Owner, Context);
}
}

void RTPSGrassCut::ResetMeadowMask(AActor& Owner)
{
	// The meadow has no BP_RTPSCharacterPlayer to initialize the shared material's mask.
	if (!FApp::CanEverRender()) return;
	auto* Interaction = LoadObject<UMaterialParameterCollection>(nullptr, GrassInteraction);
	auto* Target = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Materials/RT_GrassCut.RT_GrassCut"));
	if (!ensure(Interaction && Target)) return;
	UKismetRenderingLibrary::ClearRenderTarget2D(&Owner, Target, FLinearColor::Black);
	constexpr float Span = 16384.f; // Cover the same fixed field as the meadow bend map.
	UKismetMaterialLibrary::SetVectorParameterValue(&Owner, Interaction, TEXT("CutMapOrigin"),
		FLinearColor(-Span * .5f, -Span * .5f, 0, 0));
	UKismetMaterialLibrary::SetScalarParameterValue(&Owner, Interaction, TEXT("CutMapSize"), Span);
	UKismetMaterialLibrary::SetScalarParameterValue(&Owner, Interaction, TEXT("CutEnabled"), 1.f);
}

int32 ARTPSCharacterPlayer::CaptureGrassCut()
{
	LastGrassCut.Reset();
	UWorld* World = GetWorld();
	UMaterialParameterCollection* Interaction = FindObject<UMaterialParameterCollection>(nullptr, GrassInteraction);
	if (!World || !IsLocallyControlled() || !Interaction)
	{
		return 0;
	}

	const float Radius = UKismetMaterialLibrary::GetScalarParameterValue(this, Interaction, TEXT("CutRadius"));
	RTPSGrassCut::Capture(*this, GrassCutPiecesEffect, LastGrassCut, GetActorLocation(), Radius);
	return LastGrassCut.Num();
}

int32 RTPSGrassCut::Capture(AActor& Owner, UNiagaraSystem* Effect, TArray<FRTPSGrassCutPiece>& LastGrassCut,
	FVector Center, float Radius, TConstArrayView<FRTPSBladePath> Path, TFunctionRef<void(FVector)> BeforeCellCut)
{
	LastGrassCut.Reset();
	UWorld* World = Owner.GetWorld();
	auto* Stumps = World->GetSubsystem<URTPSGrassStumpSubsystem>();
	auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>();
	if (Radius <= 0)
	{
		return 0;
	}

	FString OutputPath;
	// The S04/S05 file describes one circular input. Blade batches use AttackId events.
	if (Path.IsEmpty()) FParse::Value(FCommandLine::Get(), TEXT("RTPSGrassCutJson="), OutputPath);
	TArray<TSharedPtr<FJsonValue>> Records;

	int32 DuplicateCount = 0;
	double MaxJoinError = 0.0;
	double MaxCurveError = 0.0;
	const FBox2D CutBounds(FVector2D(Center) - FVector2D(Radius), FVector2D(Center) + FVector2D(Radius));
	const double CutTime = World->GetTimeSeconds();
	TMap<FIntPoint, FRTPSVegetationCell> CutCells;
	for (UInstancedStaticMeshComponent* Component : Grid->QueryGrassComponents(CutBounds))
	{
		if (!IsValid(Component) || Component->GetWorld() != World || !Component->IsRegistered())
		{
			continue;
		}
		const UMaterialInterface* Material = URTPSVegetationGridSubsystem::GetGrassMaterial(*Component);
		if (!Material)
		{
			continue;
		}

		const FGrassShape Shape(*Material);
		const double VerticalExtent = FMath::Abs(Component->Bounds.Origin.Z - Center.Z) + Component->Bounds.BoxExtent.Z;
		const FVector Extent(Radius, Radius, VerticalExtent + 1.0);
		for (int32 Index : Grid->QueryGrassRoots(*Component, FBox(Center - Extent, Center + Extent)))
		{
			FTransform Transform;
			if (!Component->GetInstanceTransform(Index, Transform, true)
				|| FVector::DistSquaredXY(Transform.GetLocation(), Center) > FMath::Square(Radius)
				|| Grid->IsBurnt(Transform.GetLocation()))
			{
				continue;
			}
			if (Stumps->Contains(Component, Index))
			{
				++DuplicateCount;
				continue;
			}
			FGrassQuadratic Original;
			double CutT;
			if (!Shape.GetRestCurve(*Component, Index, Transform, Original, CutT)
				|| (!Path.IsEmpty() && !TouchesLeaf(Original, Path)))
			{
				continue;
			}
			const FIntPoint CellKey = Grid->CellCoordinates(Transform.GetLocation());
			const FRTPSVegetationCell* Cell = CutCells.Find(CellKey);
			if (!Cell)
			{
				// Snapshot only after the contacting weapon has heated this cell.
				BeforeCellCut(Transform.GetLocation());
				Cell = &CutCells.Add(CellKey, Grid->GetCellAtLocation(Transform.GetLocation()));
			}
			const float FuelFraction = 1.0f - Cell->BurnProgress;
			Stumps->Track(Component, Index, static_cast<float>(CutT), CutTime);
			Grid->RememberCut(Transform.GetLocation(), static_cast<float>(CutT));

			FGrassQuadratic Stump;
			FGrassQuadratic Tip;
			Original.Split(CutT, Stump, Tip);
			FRTPSGrassCutPiece& Piece = LastGrassCut.AddDefaulted_GetRef();
			Piece.Component = Component;
			Piece.InstanceIndex = Index;
			Piece.SourceTransform = Transform;
			Piece.CutT = CutT;
			Piece.Moisture = Cell->Moisture;
			Piece.Fuel = static_cast<float>(1.0 - CutT) * FuelFraction;
			Piece.bIgnited = Cell->bBurning && Piece.Fuel > 0.0f;
			Piece.Stump[0] = Stump.P0;
			Piece.Stump[1] = Stump.P1;
			Piece.Stump[2] = Stump.P2;
			Piece.Tip[0] = Tip.P0;
			Piece.Tip[1] = Tip.P1;
			Piece.Tip[2] = Tip.P2;
			if (OutputPath.IsEmpty())
			{
				continue;
			}
			MaxJoinError = FMath::Max(MaxJoinError, FVector::Distance(Stump.P2, Tip.P0));
			for (const double Sample : {0.0, 0.25, 0.5, 0.75, 1.0})
			{
				MaxCurveError = FMath::Max(MaxCurveError, FVector::Distance(Stump.At(Sample), Original.At(CutT * Sample)));
				MaxCurveError = FMath::Max(MaxCurveError, FVector::Distance(Tip.At(Sample), Original.At(CutT + (1.0 - CutT) * Sample)));
			}
			TSharedPtr<FJsonObject> Record = MakeShared<FJsonObject>();
			Record->SetStringField(TEXT("component"), Component->GetPathName());
			Record->SetNumberField(TEXT("instance_index"), Index);
			Record->SetField(TEXT("root"), JsonVector(Transform.GetLocation()));
			Record->SetField(TEXT("scale"), JsonVector(Transform.GetScale3D()));
			const FRotator Rotation = Transform.Rotator();
			Record->SetField(TEXT("rotation_pitch_yaw_roll"), JsonVector(FVector(Rotation.Pitch, Rotation.Yaw, Rotation.Roll)));
			Record->SetNumberField(TEXT("cut_t"), CutT);
			Record->SetNumberField(TEXT("moisture"), Piece.Moisture);
			Record->SetNumberField(TEXT("piece_fuel"), Piece.Fuel);
			Record->SetNumberField(TEXT("stump_fuel"), static_cast<float>(CutT) * FuelFraction);
			Record->SetBoolField(TEXT("piece_ignited"), Piece.bIgnited);
			Record->SetArrayField(TEXT("stump"), JsonCurve(Stump));
			Record->SetArrayField(TEXT("tip"), JsonCurve(Tip));
			Records.Add(MakeShared<FJsonValueObject>(Record));
		}
	}

	if (!OutputPath.IsEmpty())
	{
		const TSharedRef<FJsonObject> Summary = MakeShared<FJsonObject>();
		Summary->SetStringField(TEXT("map"), World->GetMapName());
		Summary->SetField(TEXT("center"), JsonVector(Center));
		Summary->SetNumberField(TEXT("radius_cm"), Radius);
		Summary->SetNumberField(TEXT("captured"), LastGrassCut.Num());
		Summary->SetNumberField(TEXT("duplicates_skipped"), DuplicateCount);
		Summary->SetNumberField(TEXT("max_join_error_cm"), MaxJoinError);
		Summary->SetNumberField(TEXT("max_curve_reconstruction_error_cm"), MaxCurveError);
		Summary->SetArrayField(TEXT("instances"), MoveTemp(Records));
		FString Line;
		const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
		FJsonSerializer::Serialize(Summary, Writer);
		FFileHelper::SaveStringToFile(Line + TEXT("\n"), *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
			&IFileManager::Get(), FILEWRITE_Append);
	}
	if (!LastGrassCut.IsEmpty())
	{
		Grid->InvalidateDistribution();
		if (!Path.IsEmpty()) MarkRoots(Owner, LastGrassCut);
		return Spawn(Owner, Effect, LastGrassCut);
	}
	return 0;
}
