#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "RTPSBossEncounter.generated.h"

class UInputAction;
class UInputMappingContext;
class UAnimSequence;
class ARTPSAshKnight;
struct FInputActionValue;

UCLASS(Abstract)
class RTPS_API ARTPSCombatCharacter : public ACharacter, public IAbilitySystemInterface
{
    GENERATED_BODY()
public:
    ARTPSCombatCharacter();
    virtual void BeginPlay() override;
    virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
    virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent,
        AController* EventInstigator, AActor* DamageCauser) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
    TObjectPtr<class URTPSCombatSystem> Combat;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
    TObjectPtr<class URTPSCombatAttributes> Attributes;

    virtual void InterruptActions();
};

UCLASS()
class RTPS_API ARTPSHero : public ARTPSCombatCharacter
{
    GENERATED_BODY()
public:
    ARTPSHero();
    virtual void PawnClientRestart() override;
    virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void Landed(const FHitResult& Hit) override;
    virtual bool CanJumpInternal_Implementation() const override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Meadow")
    TObjectPtr<class URTPSMeadowBendComponent> GrassBend;

    UPROPERTY(BlueprintReadOnly, Category="Movement")
    bool bRolling = false;

    UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="0.1"))
    float RollDuration = 0.68f;

    UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="1"))
    float RollDistance = 420.f;

    UFUNCTION(BlueprintCallable, Category="Movement")
    void RefreshGameplayInput();

private:
    friend class URTPSRollAbility;
    virtual void InterruptActions() override;
    void Move(const FInputActionValue& Value);
    void Look(const FInputActionValue& Value);
    void Sprint(const FInputActionValue& Value);
    void RequestRoll();
    void ToggleLock();
    void BeginRoll(const FVector& Direction);
    void EndRoll();

    UPROPERTY() TObjectPtr<UInputMappingContext> GameplayContext;
    UPROPERTY() TObjectPtr<UInputAction> MoveAction;
    UPROPERTY() TObjectPtr<UInputAction> LookAction;
    UPROPERTY() TObjectPtr<UInputAction> SprintAction;
    UPROPERTY() TObjectPtr<UInputAction> RollAction;
    UPROPERTY() TObjectPtr<UInputAction> LockAction;
    UPROPERTY() TObjectPtr<UInputAction> JumpAction;
    UPROPERTY() TObjectPtr<UAnimSequence> RollAnimation;
    TWeakObjectPtr<class UEnhancedInputLocalPlayerSubsystem> AppliedInput;
    FVector2D MoveAxis = FVector2D::ZeroVector;
    FVector RollDirection = FVector::ZeroVector;
    bool bSprintHeld = false;
    float SprintTime = 0.f;
    bool bRollRequested = false;
    uint16 RollSource = 0;
};

UCLASS()
class RTPS_API ARTPSAshKnight : public ARTPSCombatCharacter
{
    GENERATED_BODY()
public:
    ARTPSAshKnight();
};

UCLASS()
class RTPS_API ARTPSBossPlayerController : public APlayerController
{
    GENERATED_BODY()
public:
    virtual void UpdateRotation(float DeltaTime) override;
    void ToggleLock();

    UPROPERTY(BlueprintReadOnly, Category="Targeting")
    TWeakObjectPtr<ARTPSAshKnight> LockTarget;

    UPROPERTY(EditDefaultsOnly, Category="Targeting")
    float LockRange = 2500.f;

private:
    bool InRange(const ARTPSAshKnight* Target) const;
};

UCLASS()
class RTPS_API ARTPSBossGameState : public AGameStateBase
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    bool bEncounterReady = false;

    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    TObjectPtr<ARTPSAshKnight> AshKnight;
};

UCLASS()
class RTPS_API ARTPSBossGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ARTPSBossGameMode();
    virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
    virtual void BeginPlay() override;

private:
    void PrepareEncounter();
    FTimerHandle PrepareTimer;
    double PrepareDeadline = 0;
};
