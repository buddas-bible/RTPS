#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "BossEncounter/RTPSStrike.h"
#include "RTPSKnightPatterns.generated.h"

class ARTPSAshKnight;
class ARTPSHero;
class ARTPSBossGameState;
struct FOnAttributeChangeData;

USTRUCT(BlueprintType)
struct FRTPSKnightPattern
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere,BlueprintReadOnly) ERTPSStrike Strike = ERTPSStrike::Cleave;
    // 0 = both phases
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0",ClampMax="2")) int32 Phase = 0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0")) float NearCm = 0;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="1")) float FarCm = 200;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="1",ClampMax="180")) float HalfAngle = 60;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0")) float TrackUntil = .25f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0.05")) float Windup = .45f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0.05")) float Recovery = .85f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0")) float Weight = 1;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) bool bParryable = true;
};

UCLASS(BlueprintType)
class RTPS_API URTPSKnightPatterns : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly) TArray<FRTPSKnightPattern> Patterns;
    int32 Choose(FRandomStream& RNG, int32 Phase, float Distance, float Angle, int32 Last) const;
    bool IsUsable() const;
};

UCLASS(BlueprintType)
class RTPS_API URTPSKnightEncounter : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere,BlueprintReadOnly) TObjectPtr<URTPSKnightPatterns> PatternSet;
    UPROPERTY(EditAnywhere,BlueprintReadOnly) int32 Seed = 9147;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="100")) float EngageCm = 780;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="1")) float PursuitSpeed = 310;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="1")) float TurnSpeed = 240;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0.1")) float GustSeconds = 7.f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0.1")) float CriticalGustSeconds = 3.f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0",ClampMax="1")) float ChainChance = .20f;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,meta=(ClampMin="0",ClampMax="1")) float CriticalChainChance = .75f;
};

UENUM(BlueprintType)
enum class ERTPSPatternState : uint8 { Waiting, Pursuit, Windup, Rush, Airborne, Striking, Recovery, Stopped };

UCLASS()
class RTPS_API URTPSKnightPatternComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    bool Initialize(ARTPSHero& Player, ARTPSBossGameState& Game);
    void Advance(float Dt);
    void Stop(const TCHAR* Reason);
    void FinishTransition();
    float MinimumHealth() const { return LowestHP; }
    UPROPERTY(BlueprintReadOnly) ERTPSPatternState Stage = ERTPSPatternState::Waiting;
    UPROPERTY(BlueprintReadOnly) ERTPSStrike Current = ERTPSStrike::Cleave;
    UPROPERTY(BlueprintReadOnly) bool bTargetLocked = false;
    UPROPERTY(BlueprintReadOnly) bool bCritical = false;
    UPROPERTY(BlueprintReadOnly) int32 GustCount = 0;
    UPROPERTY(BlueprintReadOnly) int32 ChainCount = 0;
    UPROPERTY(BlueprintReadOnly) int32 PatternsStarted = 0;
    UPROPERTY(BlueprintReadOnly) TObjectPtr<URTPSKnightEncounter> Definition;
private:
    friend struct FRTPSPatternProbe;
    friend class URTPSMeadowDirector;
    friend struct FRTPSBladeFireProbe;
    friend struct FMeadowDemoRun;
    UPROPERTY() TObjectPtr<ARTPSAshKnight> Knight;
    UPROPERTY() TObjectPtr<ARTPSHero> Hero;
    UPROPERTY() TObjectPtr<ARTPSBossGameState> State;
    FRandomStream Stream;
    FRTPSKnightPattern Active;
    int32 Previous = INDEX_NONE;
    double Since = 0, NextGust = 0, ReadyAt = 0;
    float LowestHP = 1;
    FVector Heading = FVector::ForwardVector;
    float LockedDistance = 0;
    bool bFollowUp = false;
    bool bPending = false;
    bool bShoulderHit = false;
    int32 Sequence = 0;

    void ObserveHealth(const FOnAttributeChangeData& Change);
    void Start(int32 Index, const TCHAR* Reason);
    void Enter(ERTPSPatternState NewStage);
    void Cancel(const TCHAR* Reason);
    void Recover();
    void Gust(const TCHAR* Reason);
    void Strike();
    void StepRush(float Dt);
    void Face(float Dt);
    void Record(const TCHAR* Event, const TCHAR* Reason);
};
