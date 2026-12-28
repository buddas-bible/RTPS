#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "BossEncounter/RTPSStrike.h"
#include "BossEncounter/RTPSHotbar.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/HUD.h"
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

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
    TObjectPtr<class URTPSBladeComponent> Blade;
    virtual void InterruptActions();
private:
    UPROPERTY() TObjectPtr<UAnimSequence> RecoilClip;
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
    UPROPERTY(BlueprintReadOnly, Category="Combat") bool bCharging = false;

    UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="0.1"))
    float RollDuration = 0.68f;

    UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="1"))
    float RollDistance = 420.f;

    UFUNCTION(BlueprintCallable, Category="Movement")
    void RefreshGameplayInput();
    virtual void InterruptActions() override;

private:
    friend class URTPSRollAbility;
    friend class ARTPSBossPlayerController;
    friend struct FMeadowActions;
    bool CanStartAction() const;
    void BeginHeavy();
    void ReleaseHeavy();
    void CancelHeavy();
    void LowerGuard();
    void Spin();
    void RaiseGuard();
    void StopStance();
    void HoldPose(UAnimSequence* Clip);
    double ChargeStart = 0;
    UPROPERTY() TObjectPtr<class UAnimMontage> Stance;
    UPROPERTY() TObjectPtr<UAnimSequence> GuardClip;
    UPROPERTY() TObjectPtr<UAnimSequence> ChargeClip;
    UPROPERTY() TObjectPtr<UInputAction> GuardAction;
    UPROPERTY() TObjectPtr<UInputAction> SpinAction;
    UPROPERTY() TObjectPtr<UInputAction> HeavyAction;
    void Move(const FInputActionValue& Value);
    void Look(const FInputActionValue& Value);
    void Sprint(const FInputActionValue& Value);
    void RequestRoll();
    void RequestAttack();
    void Retry();
    void ToggleLock();
    void BeginRoll(const FVector& Direction);
    void EndRoll();

    UPROPERTY() TObjectPtr<UInputMappingContext> GameplayContext;
    UPROPERTY() TObjectPtr<UInputAction> AttackAction;
    UPROPERTY() TObjectPtr<UInputAction> RetryAction;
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
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Combat")
    TObjectPtr<class URTPSKnightPatternComponent> Patterns;
    UFUNCTION(BlueprintCallable, Category="Combat")
    bool Attack(bool bSmash);
};

UCLASS()
class RTPS_API ARTPSBossPlayerController : public APlayerController
{
    GENERATED_BODY()
public:
    ARTPSBossPlayerController();
    virtual void SetupInputComponent() override;
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    virtual void FlushPressedKeys() override;
    bool IsDirectKey(FKey Key) const;
    FMeadowActions Actions;
    UPROPERTY(Transient) TObjectPtr<class URTPSMeadowInventory> Inventory;
    void RefreshInventory();
    void ShowEnding(FGuid Id);
    bool ResultInput(FKey Key, bool bPress);
    const FMeadowResult* ActiveResult() const;
    FGuid Reviewing;
    EMeadowClaim ClaimState = EMeadowClaim::Ready;
    bool bEnding = false;
    bool bDemoTitle = false;
    bool bTitlePainted = false;
    void OpenDemoTitle();
    void EnterDemo();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void UpdateRotation(float DeltaTime) override;

    void InitializeMeadowHUD(ARTPSHero& Hero, ARTPSAshKnight& Knight);
    UFUNCTION(BlueprintCallable, Category="MeadowHUD")
    void RebuildMeadowHUD();
    UFUNCTION(BlueprintCallable, Category="MeadowHUD")
    void ToggleMeadowHUD();
    void ToggleLayoutEdit();
    UFUNCTION(BlueprintCallable, Category="MeadowHUD")
    void CaptureMeadowHUD(FName Step);

    UPROPERTY(Transient, BlueprintReadOnly, Category="MeadowHUD")
    TObjectPtr<class URTPSBossHUDRoot> MeadowHUD;

    DECLARE_MULTICAST_DELEGATE_OneParam(FLockChanged, bool);
    FLockChanged OnLockChanged;
    void ToggleLock();

    UPROPERTY(BlueprintReadOnly, Category="Targeting")
    TWeakObjectPtr<ARTPSAshKnight> LockTarget;

    UPROPERTY(EditDefaultsOnly, Category="Targeting")
    float LockRange = 2500.f;

private:
    friend struct FMeadowActions;
    TSet<FKey> Modifiers;
    bool bCtrlTap = false;
    int32 HUDSequence = 0;
    UPROPERTY() TSoftClassPtr<class URTPSBossHUDRoot> MeadowHUDClass;
    UPROPERTY(Transient) TObjectPtr<class URTPSBossHUDModel> HUDModel;
    bool InRange(const ARTPSAshKnight* Target) const;
};

UENUM(BlueprintType)
enum class ERTPSDuelResult : uint8 { Fighting, Victory, Defeat };

UCLASS()
class RTPS_API ARTPSBossGameState : public AGameStateBase
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    bool bEncounterReady = false;
    bool bLayoutEditing = false;
    bool bInCombat = false;
    FMeadowResult Summary;
    double CombatStart = -1;
    UPROPERTY(BlueprintReadOnly,Category="Encounter") int32 BossPhase = 1;
    UPROPERTY(BlueprintReadOnly,Category="Encounter") int32 PhaseChanges = 0;
    UPROPERTY(BlueprintReadOnly,Category="Encounter") bool bTransitioning = false;
    DECLARE_MULTICAST_DELEGATE_OneParam(FPhaseChanged, int32);
    FPhaseChanged OnPhaseChanged;
    DECLARE_MULTICAST_DELEGATE_OneParam(FDuelEnded, bool);
    FDuelEnded OnDuelEnded;
    UPROPERTY(BlueprintReadOnly, Category="Encounter") ERTPSDuelResult Result = ERTPSDuelResult::Fighting;
    UPROPERTY(BlueprintReadOnly, Category="Encounter") int32 Decisions = 0;
    UPROPERTY(BlueprintReadOnly, Category="Encounter") FGuid AttemptId;
    UPROPERTY(BlueprintReadOnly, Category="Encounter") int32 LastAttackId = 0;

    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    TObjectPtr<ARTPSAshKnight> AshKnight;
};

UCLASS()
class RTPS_API ARTPSDuelHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
    virtual void ShowHUD() override;
};

UCLASS()
class RTPS_API ARTPSBossGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ARTPSBossGameMode();
    UPROPERTY(VisibleAnywhere) TObjectPtr<class URTPSMeadowDirector> Director;
    virtual void Tick(float DeltaSeconds) override;
    void QueueStrike(ARTPSCombatCharacter* Source, ARTPSCombatCharacter* Target, int32 AttackId);
    void CancelKnightStrikes();
    void Retry();
    virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
    virtual void BeginPlay() override;

    UPROPERTY(EditDefaultsOnly, Category="Meadow|Fire", meta=(ClampMin="0"))
    float FireDamage = 5.f;
    UPROPERTY(EditDefaultsOnly, Category="Meadow|Fire", meta=(ClampMin="0.05", Units="s"))
    float FireInterval = .5f;
    UPROPERTY(EditDefaultsOnly, Category="Meadow|Fire", meta=(ClampMin="0", Units="cm"))
    float FireHeightTolerance = 20.f;

private:
    friend struct FRTPSPatternProbe;
    struct FStrike
    {
        TWeakObjectPtr<ARTPSCombatCharacter> Source;
        TWeakObjectPtr<ARTPSCombatCharacter> Target;
        int32 AttackId;
        ERTPSStrike Type;
        bool bCounter;
        bool bParryable;
    };
    TArray<FStrike> Strikes;
    void CheckFireContact(ARTPSCombatCharacter& Target, double& NextHit);
    double NextHeroFireHit = 0;
    double NextKnightFireHit = 0;
    bool bRestarting = false;
    void PrepareEncounter();
    FTimerHandle PrepareTimer;
    double PrepareDeadline = 0;
};
