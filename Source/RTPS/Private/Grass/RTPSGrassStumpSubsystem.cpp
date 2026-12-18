#include "Grass/RTPSGrassStumpSubsystem.h"

#include "Algo/BinarySearch.h"
#include "Algo/Reverse.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr float StumpHoldSeconds = 3.0f;
constexpr float StumpFadeSeconds = 1.0f;
constexpr float UpdateInterval = 1.0f / 30.0f;
}

void URTPSGrassStumpSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	IndexUpdates = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddUObject(
		this, &URTPSGrassStumpSubsystem::OnIndexUpdated);
}

void URTPSGrassStumpSubsystem::Deinitialize()
{
	FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(IndexUpdates);
	GetWorld()->GetTimerManager().ClearTimer(Timer);
	Pending.Reset();
	Super::Deinitialize();
}

void URTPSGrassStumpSubsystem::OnIndexUpdated(UInstancedStaticMeshComponent* Component,
	TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
	if (!bRemoving && !Updates.IsEmpty())
	{
		// A replacement generation owns its instances. Never carry pending cuts into it.
		Pending.Remove(Component);
	}
}

bool URTPSGrassStumpSubsystem::RemoveGrassInstances(UInstancedStaticMeshComponent& Component, TArray<int32>& Indices)
{
	Indices.Sort(TGreater<int32>());
	const int32 Before = Component.GetInstanceCount();
	const bool bOriginalSwap = Component.bSupportRemoveAtSwap;
	Component.SetRemoveSwap();
	const bool bUsedSwap = Component.SupportsRemoveSwap();
	{
		TGuardValue<bool> Removing(bRemoving, true);
		Component.RemoveInstances(Indices, true);
	}
	Component.bSupportRemoveAtSwap = bOriginalSwap;

	const int32 After = Component.GetInstanceCount();
	if (After == Before)
	{
		return bUsedSwap;
	}
	GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>()->InvalidateDistribution();
	FComponentStumps* Batch = Pending.Find(&Component);
	if (!Batch)
	{
		return bUsedSwap;
	}
	if (Batch->InstanceCount != Before || Before - After != Indices.Num())
	{
		Batch->Stumps.Reset();
		Batch->InstanceCount = After;
		return bUsedSwap;
	}
	Batch->InstanceCount = After;
	for (int32 Index : Indices)
	{
		Batch->Stumps.Remove(Index);
	}
	if (bUsedSwap)
	{
		int32 Last = Before - 1;
		for (int32 Index : Indices)
		{
			FStump Moved;
			if (Index != Last && Batch->Stumps.RemoveAndCopyValue(Last, Moved))
			{
				Batch->Stumps.Add(Index, MoveTemp(Moved));
			}
			--Last;
		}
	}
	else
	{
		Algo::Reverse(Indices);
		TMap<int32, FStump> Relocated;
		for (auto& Entry : Batch->Stumps)
		{
			Relocated.Add(Entry.Key - Algo::LowerBound(Indices, Entry.Key), MoveTemp(Entry.Value));
		}
		Batch->Stumps = MoveTemp(Relocated);
	}
	return bUsedSwap;
}

bool URTPSGrassStumpSubsystem::Contains(UInstancedStaticMeshComponent* Component, int32 Index)
{
	return GetRemainingFraction(Component, Index) < 1.0f;
}

float URTPSGrassStumpSubsystem::GetRemainingFraction(UInstancedStaticMeshComponent* Component, int32 Index)
{
	FComponentStumps* Batch = Pending.Find(Component);
	if (!Batch)
	{
		return 1.0f;
	}
	if (Batch->InstanceCount != Component->GetInstanceCount())
	{
		Pending.Remove(Component);
		return 1.0f;
	}
	const FStump* Stump = Batch->Stumps.Find(Index);
	FTransform Current;
	return Stump && Component->GetInstanceTransform(Index, Current) && Current.Equals(Stump->Expected)
		? Stump->RemainingFraction : 1.0f;
}

double URTPSGrassStumpSubsystem::GetFadeAlpha(double CutTime, double Now)
{
	return (Now - CutTime - StumpHoldSeconds) / StumpFadeSeconds;
}

bool URTPSGrassStumpSubsystem::ApplyFade(UInstancedStaticMeshComponent& Component, int32 Index, FStump& Stump, double Alpha)
{
	FTransform Smaller = Stump.Original;
	Smaller.SetScale3D(Stump.Original.GetScale3D() * FMath::InterpEaseInOut(1.0, 0.01, Alpha, 2.0));
	return Component.UpdateInstanceTransform(Index, Smaller, false, false, true)
		&& Component.GetInstanceTransform(Index, Stump.Expected);
}

bool URTPSGrassStumpSubsystem::Track(UInstancedStaticMeshComponent* Component, int32 Index, float RemainingFraction,
	double CutTime, double FadeAlpha)
{
	FTransform Original;
	if (!Component->GetInstanceTransform(Index, Original))
	{
		return false;
	}
	FComponentStumps& Batch = Pending.FindOrAdd(Component);
	Batch.InstanceCount = Component->GetInstanceCount();
	FStump& Stump = Batch.Stumps.Add(Index, {Original, Original, CutTime, RemainingFraction});
	if (!GetWorld()->GetTimerManager().IsTimerActive(Timer))
	{
		GetWorld()->GetTimerManager().SetTimer(Timer, this, &URTPSGrassStumpSubsystem::UpdateStumps, UpdateInterval, true);
	}
	return FadeAlpha > 0.0 && ApplyFade(*Component, Index, Stump, FadeAlpha);
}

void URTPSGrassStumpSubsystem::UpdateStumps()
{
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto BatchIt = Pending.CreateIterator(); BatchIt; ++BatchIt)
	{
		UInstancedStaticMeshComponent* Component = BatchIt.Key().Get();
		FComponentStumps& Batch = BatchIt.Value();
		if (!Component || !Component->IsRegistered() || Component->GetInstanceCount() != Batch.InstanceCount)
		{
			BatchIt.RemoveCurrent();
			continue;
		}

		bool bScaled = false;
		TArray<int32> Expired;
		for (auto StumpIt = Batch.Stumps.CreateIterator(); StumpIt; ++StumpIt)
		{
			const int32 Index = StumpIt.Key();
			FStump& Stump = StumpIt.Value();
			FTransform Current;
			if (!Component->GetInstanceTransform(Index, Current) || !Current.Equals(Stump.Expected))
			{
				StumpIt.RemoveCurrent();
				continue;
			}
			const double Alpha = GetFadeAlpha(Stump.CutTime, Now);
			if (Alpha >= 1.0)
			{
				Expired.Add(Index);
			}
			else if (Alpha > 0.0)
			{
				bScaled |= ApplyFade(*Component, Index, Stump, Alpha);
			}
		}

		if (!Expired.IsEmpty())
		{
			Expired.Sort(TGreater<int32>());
			// Keep one unusually large group from monopolizing a single frame.
			constexpr int32 MaxStumpsPerBatch = 2048;
			Expired.SetNum(FMath::Min(Expired.Num(), MaxStumpsPerBatch), EAllowShrinking::No);
			const int32 Before = Batch.InstanceCount;
			const double Start = FPlatformTime::Seconds();
			const bool bUsedSwap = RemoveGrassInstances(*Component, Expired);
			const double RemoveMs = (FPlatformTime::Seconds() - Start) * 1000.0;

			FString Path;
			if (FParse::Value(FCommandLine::Get(), TEXT("RTPSGrassStumpJson="), Path) && !Path.IsEmpty())
			{
				const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
				Record->SetStringField(TEXT("component"), Component->GetPathName());
				Record->SetNumberField(TEXT("before"), Before);
				Record->SetNumberField(TEXT("after"), Batch.InstanceCount);
				Record->SetNumberField(TEXT("requested"), Expired.Num());
				Record->SetNumberField(TEXT("remove_ms"), RemoveMs);
				Record->SetNumberField(TEXT("world_seconds"), Now);
				Record->SetBoolField(TEXT("swap_remove"), bUsedSwap);
				FString Line;
				const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
				FJsonSerializer::Serialize(Record, Writer);
				FFileHelper::SaveStringToFile(Line + TEXT("\n"), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
					&IFileManager::Get(), FILEWRITE_Append);
			}
		}
		if (bScaled)
		{
			Component->MarkRenderStateDirty();
		}
		if (Batch.Stumps.IsEmpty())
		{
			BatchIt.RemoveCurrent();
		}
	}
	if (Pending.IsEmpty())
	{
		GetWorld()->GetTimerManager().ClearTimer(Timer);
	}
}
