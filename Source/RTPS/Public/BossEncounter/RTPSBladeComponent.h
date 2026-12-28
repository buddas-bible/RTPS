#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "BossEncounter/RTPSStrike.h"
#include "RTPSBladeComponent.generated.h"

class ARTPSCombatCharacter;
class UAnimMontage;
class UAnimSequence;
class UNiagaraSystem;
struct FRTPSBladePath;

// The grip is the local origin. Geometry and collision share the very same edge dimensions.
UCLASS()
class RTPS_API URTPSBladeComponent : public UProceduralMeshComponent
{
    GENERATED_BODY()
public:
    URTPSBladeComponent(const FObjectInitializer& ObjectInitializer);
    virtual void BeginPlay() override;
    void Equip(bool bGreatsword, UAnimSequence* Clip);
    bool IsEquipped() const { return bEquipped; }
    bool SetEquipped(bool bNewEquipped);
    bool StartSwing(ERTPSStrike Type);
    bool BeginRush(ERTPSStrike Type, const FVector& Direction);
    void SampleRush(const FVector& Direction);
    void EndRush();
    void Telegraph(ERTPSStrike Type, float Seconds);
    void EndTelegraph();
    void SetFlaming(bool bEnabled);
    bool IsFlaming() const { return bFlaming; }
    bool bParryable = false;
    bool RequestLight();
    bool CanCancel() const;
    void AdvanceChain();

    UPROPERTY(BlueprintReadOnly, Category="Blade") ERTPSStrike Strike = ERTPSStrike::Light;
    UPROPERTY(BlueprintReadOnly, Category="Blade") bool bQueuedLight = false;
    UPROPERTY(BlueprintReadOnly, Category="Blade") bool bCounter = false;
    UPROPERTY(BlueprintReadOnly, Category="Blade") float LastPosition = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 PressureCount = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") FVector PressurePoint = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly, Category="Blade") FVector PressureDirection = FVector::ZeroVector;
    void Interrupt();
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

    UPROPERTY(BlueprintReadOnly, Category="Blade") bool bAttacking = false;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 AttackId = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 Samples = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 Contacts = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 DamageEvents = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 GrassRoots = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") int32 GrassPieces = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") FVector FirstRoot = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly, Category="Blade") FVector LastTip = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly, Category="Blade") float PoseError = 0;
    UPROPERTY(BlueprintReadOnly, Category="Blade") bool bInterrupted = false;

private:
    friend struct FRTPSVisualProbe;
    friend struct FMeadowBenchmark;
    friend struct FRTPSBladeFireProbe;
    friend class URTPSMeadowDirector;
    friend struct FRTPSDirectionProbe;
    bool bFinishAfterSweep = false;
    bool bFlaming = false;
    int32 Activations = 0;
    UPROPERTY() TObjectPtr<UAnimMontage> Tell;
    UPROPERTY() TObjectPtr<class USoundBase> DrawSound;
    UPROPERTY() TObjectPtr<class UMaterialInterface> EmberMaterial;
    UPROPERTY() TObjectPtr<class UMaterialInterface> Fissures;
    UPROPERTY() TObjectPtr<class URTPSBladeEmbers> Embers;
    TSet<FIntPoint> HeatCells;
    int32 Ignitions = 0, BurningPieces = 0, Scrapes = 0;
    FVector LastSpark = FVector::ZeroVector;
    void BeginTrace();
    void Heat(FVector Position, bool bGround);
    bool GroundAt(FVector Point, FVector& Surface) const;
    void SweepTip(const FRTPSBladePath& Tip);
    FRotator DragRotation(FVector Direction, float Pull) const;
    bool bRushing = false;
    FQuat GripRotation = FQuat::Identity;
    bool bEquipped = true;
    UPROPERTY() TObjectPtr<UAnimSequence> Swing;
    UPROPERTY() TObjectPtr<UAnimMontage> Montage;
    UPROPERTY() TObjectPtr<UNiagaraSystem> Pieces;
    TSet<TWeakObjectPtr<ARTPSCombatCharacter>> HitTargets;
    FTransform StartPose;
    FTransform PreviousEdge;
    UPROPERTY() TObjectPtr<UAnimSequence> PrimaryClip;
    UPROPERTY() TMap<ERTPSStrike, TObjectPtr<UAnimSequence>> Moves;
    void ApplyPressure(const FVector& From, const FVector& To);
    UPROPERTY() bool bHeavy = false;
    FTransform Sample(float Time) const;
    void BlendOut(UAnimMontage* Clip, bool bWasInterrupted);
    float Guard = 0;
    float Length = 0;
    float HalfWidth = 0;
    void Finish(bool bCancel);
    void BuildSword();
    void Trace(const FTransform& From, const FTransform& To, TArray<FRTPSBladePath>& Paths);
    void Resolve(TConstArrayView<FRTPSBladePath> Paths);
};
