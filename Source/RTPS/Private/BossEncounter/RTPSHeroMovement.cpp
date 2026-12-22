#include "BossEncounter/RTPSBossEncounter.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatEffects.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"
#include "InputAction.h"
#include "InputMappingContext.h"

void ARTPSHero::PawnClientRestart()
{
    Super::PawnClientRestart();
    RefreshGameplayInput();
}

void ARTPSHero::RefreshGameplayInput()
{
    if (AppliedInput.IsValid()) AppliedInput->RemoveMappingContext(GameplayContext);
    const auto* PC = Cast<APlayerController>(Controller);
    AppliedInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC ? PC->GetLocalPlayer() : nullptr);
    if (AppliedInput.IsValid())
    {
        AppliedInput->AddMappingContext(GameplayContext, 0);
    }
    StopStance();
    MoveAxis = FVector2D::ZeroVector;
    bRollRequested = false;
    bSprintHeld = false;
    GetCharacterMovement()->MaxWalkSpeed = 330.f;
    StopJumping();
}

void ARTPSHero::EndPlay(const EEndPlayReason::Type Reason)
{
    if (AppliedInput.IsValid()) AppliedInput->RemoveMappingContext(GameplayContext);
    Super::EndPlay(Reason);
}

void ARTPSHero::SetupPlayerInputComponent(UInputComponent* Input)
{
    Super::SetupPlayerInputComponent(Input);
    auto* Enhanced = CastChecked<UEnhancedInputComponent>(Input);
    Enhanced->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ThisClass::Move);
    Enhanced->BindAction(LookAction, ETriggerEvent::Triggered, this, &ThisClass::Look);
    Enhanced->BindAction(SprintAction, ETriggerEvent::Started, this, &ThisClass::Sprint);
    Enhanced->BindAction(LockAction, ETriggerEvent::Started, this, &ThisClass::ToggleLock);
    Enhanced->BindAction(HeavyAction, ETriggerEvent::Started, this, &ThisClass::BeginHeavy);
    Enhanced->BindAction(HeavyAction, ETriggerEvent::Completed, this, &ThisClass::ReleaseHeavy);
    Enhanced->BindAction(HeavyAction, ETriggerEvent::Canceled, this, &ThisClass::CancelHeavy);
    Enhanced->BindAction(SpinAction, ETriggerEvent::Started, this, &ThisClass::Spin);
    Enhanced->BindAction(GuardAction, ETriggerEvent::Started, this, &ThisClass::RaiseGuard);
    Enhanced->BindAction(AttackAction, ETriggerEvent::Started, this, &ThisClass::RequestAttack);
    Enhanced->BindAction(RetryAction, ETriggerEvent::Started, this, &ThisClass::Retry);
    Enhanced->BindAction(RollAction, ETriggerEvent::Started, this, &ThisClass::RequestRoll);
    Enhanced->BindAction(JumpAction, ETriggerEvent::Started, this, &ACharacter::Jump);
    for (auto Event : {ETriggerEvent::Completed, ETriggerEvent::Canceled})
    {
        Enhanced->BindAction(GuardAction, Event, this, &ThisClass::LowerGuard);
        Enhanced->BindAction(MoveAction, Event, this, &ThisClass::Move);
        Enhanced->BindAction(SprintAction, Event, this, &ThisClass::Sprint);
        Enhanced->BindAction(JumpAction, Event, this, &ACharacter::StopJumping);
    }
}

void ARTPSHero::Move(const FInputActionValue& Value)
{
    MoveAxis = Value.Get<FVector2D>();
}

void ARTPSHero::Look(const FInputActionValue& Value)
{
    auto* PC = Cast<ARTPSBossPlayerController>(Controller);
    if (!PC || PC->LockTarget.IsValid()) return;
    const FVector2D Delta = Value.Get<FVector2D>();
    AddControllerYawInput(Delta.X);
    AddControllerPitchInput(-Delta.Y);
}

void ARTPSHero::Sprint(const FInputActionValue& Value)
{
    bSprintHeld = Value.Get<bool>() && Combat->CanAct();
}

void ARTPSHero::ToggleLock()
{
    if (auto* PC = Cast<ARTPSBossPlayerController>(Controller)) PC->ToggleLock();
}

bool ARTPSHero::CanStartAction() const
{
    const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    return State && State->bEncounterReady && !State->bLayoutEditing && State->Result == ERTPSDuelResult::Fighting &&
        Combat->CanAct() && !bRolling && !bRollRequested && !bPressedJump &&
        GetCharacterMovement()->IsMovingOnGround();
}

void ARTPSHero::RequestAttack()
{
    if (CanStartAction() && !bCharging && !Combat->IsGuarding() && Blade->RequestLight())
        GetCharacterMovement()->StopMovementImmediately();
}

void ARTPSHero::Spin()
{
    if (CanStartAction() && !bCharging && !Combat->IsGuarding() && Blade->StartSwing(ERTPSStrike::Spin))
        GetCharacterMovement()->StopMovementImmediately();
}

void ARTPSHero::HoldPose(UAnimSequence* Clip)
{
    GetCharacterMovement()->StopMovementImmediately();
    if (Clip && GetMesh()->GetAnimInstance())
        Stance = GetMesh()->GetAnimInstance()->PlaySlotAnimationAsDynamicMontage(Clip, TEXT("DefaultSlot"), .1f, .1f, 1, 1000);
}

void ARTPSHero::StopStance()
{
    bCharging = false;
    Combat->SetGuard(false);
    if (Stance && GetMesh()->GetAnimInstance())
        GetMesh()->GetAnimInstance()->Montage_Stop(.08f, Stance);
    Stance = nullptr;
}

void ARTPSHero::BeginHeavy()
{
    if (!CanStartAction() || Blade->bAttacking || bCharging || Combat->IsGuarding() ||
        Attributes->GetStamina() < RTPSStrike::Get(ERTPSStrike::Heavy).Cost) return;
    bCharging = true;
    ChargeStart = GetWorld()->GetTimeSeconds();
    HoldPose(ChargeClip);
}

void ARTPSHero::ReleaseHeavy()
{
    if (!bCharging) return;
    const bool Full = GetWorld()->GetTimeSeconds() - ChargeStart >= RTPSStrike::ChargeTime;
    StopStance();
    if (CanStartAction()) Blade->StartSwing(Full ? ERTPSStrike::Charged : ERTPSStrike::Heavy);
}

void ARTPSHero::CancelHeavy()
{
    if (bCharging) StopStance();
}

void ARTPSHero::RaiseGuard()
{
    if (!CanStartAction() || !Blade->CanCancel() || Combat->IsGuarding() || Attributes->GetStamina() <= 0) return;
    Blade->Interrupt();
    CancelHeavy();
    Combat->SetGuard(true);
    HoldPose(GuardClip);
}

void ARTPSHero::LowerGuard()
{
    if (Combat->IsGuarding()) StopStance();
}

void ARTPSHero::Retry()
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()) Mode->Retry();
}

void ARTPSHero::RequestRoll()
{
    if (CanStartAction() && Blade->CanCancel()) bRollRequested = true;
}

void ARTPSHero::BeginRoll(const FVector& Direction)
{
    Blade->Interrupt();
    StopStance();
    Combat->BeginDodge();
    bRolling = true;
    StopJumping();
    auto* Movement = GetCharacterMovement();
    Movement->bOrientRotationToMovement = false;
    SetActorRotation(Direction.Rotation());

    // The clip is in place. CharacterMovement owns the sweep, including wall and floor contacts.
    auto Motion = MakeShared<FRootMotionSource_MoveToForce>();
    Motion->InstanceName = TEXT("MeadowRoll");
    Motion->Priority = 500;
    Motion->AccumulateMode = ERootMotionAccumulateMode::Override;
    Motion->StartLocation = GetActorLocation();
    Motion->TargetLocation = Motion->StartLocation + Direction * RollDistance;
    Motion->Duration = RollDuration;
    Motion->bRestrictSpeedToExpected = true;
    Motion->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::SetVelocity;
    Motion->FinishVelocityParams.SetVelocity = FVector::ZeroVector;
    RollSource = Movement->ApplyRootMotionSource(Motion);
    if (RollAnimation)
    {
        GetMesh()->PlayAnimation(RollAnimation, false);
        GetMesh()->SetPlayRate(RollAnimation->GetPlayLength() / RollDuration);
    }
}

void ARTPSHero::EndRoll()
{
    bRolling = false;
    GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
}

void ARTPSHero::InterruptActions()
{
    StopStance();
    bRollRequested = false;
    bSprintHeld = false;
    GetCharacterMovement()->MaxWalkSpeed = 330.f;
    if (bRolling)
    {
        GetCharacterMovement()->RemoveRootMotionSourceByID(RollSource);
        EndRoll();
    }
    Super::InterruptActions();
}

void ARTPSHero::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const auto* PC = Cast<ARTPSBossPlayerController>(Controller);
    if (!PC || !IsLocallyControlled() || !Combat->CanAct()) return;
    auto* Movement = GetCharacterMovement();
    if (bRolling && !Movement->GetRootMotionSourceByID(RollSource)) EndRoll();

    const FRotator View(0, PC->GetControlRotation().Yaw, 0);
    const FVector Input = View.RotateVector(FVector(MoveAxis.Y, MoveAxis.X, 0)).GetClampedToMaxSize(1);
    // Resolve both actions after Enhanced Input dispatch, even on a simultaneous direction + roll.
    if (bRollRequested && !bRolling && Movement->IsMovingOnGround() && !bPressedJump)
    {
        RollDirection = Input.GetSafeNormal();
        Combat->TryActivateAbilityByClass(URTPSRollAbility::StaticClass());
    }
    bRollRequested = false;
    Blade->AdvanceChain();
    if (bRolling || Blade->bAttacking || Combat->IsGuarding() || bCharging) return;

    const bool bSprintInput = bSprintHeld && !Input.IsNearlyZero() && Movement->IsMovingOnGround();
    if (bSprintInput && Movement->Velocity.SizeSquared2D() > 1.f)
    {
        // Preserve fractions across short taps and avoid applying effects every frame.
        SprintTime += DeltaSeconds;
        if (SprintTime >= 0.1f)
        {
            if (!Combat->PaySprint(SprintTime)) bSprintHeld = false;
            SprintTime = 0.f;
        }
    }
    Movement->MaxWalkSpeed = bSprintInput && bSprintHeld ? 650.f : 330.f;
    const auto* Focus = PC->LockTarget.Get();
    Movement->bOrientRotationToMovement = !Focus;
    if (Focus) SetActorRotation((Focus->GetActorLocation() - GetActorLocation()).GetSafeNormal2D().Rotation());
    AddMovementInput(Input.GetSafeNormal(), Input.Size());
}

bool ARTPSHero::CanJumpInternal_Implementation() const
{
    return Combat->CanAct() && !bCharging && !Combat->IsGuarding() && !Blade->bAttacking && !bRolling && Super::CanJumpInternal_Implementation();
}

void ARTPSHero::Landed(const FHitResult& Hit)
{
    Super::Landed(Hit);
    GrassBend->Land(Hit.ImpactPoint);
}

bool ARTPSBossPlayerController::InRange(const ARTPSAshKnight* Target) const
{
    return GetPawn() && IsValid(Target) && !Target->IsActorBeingDestroyed() && !Target->Combat->IsDead()
        && GetPawn()->GetSquaredDistanceTo(Target) <= FMath::Square(LockRange);
}

void ARTPSBossPlayerController::ToggleLock()
{
    const auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    ARTPSAshKnight* Candidate = State ? State->AshKnight.Get() : nullptr;
    const bool WasLocked = LockTarget.IsValid();
    LockTarget = !WasLocked && InRange(Candidate) ? Candidate : nullptr;
    if (WasLocked != LockTarget.IsValid()) OnLockChanged.Broadcast(LockTarget.IsValid());
}

void ARTPSBossPlayerController::UpdateRotation(float DeltaTime)
{
    const auto* Target = LockTarget.Get();
    if (InRange(Target))
    {
        const FVector Eye = GetPawn()->GetActorLocation() + FVector(0, 0, 85);
        const FRotator Aim = (Target->GetActorLocation() - Eye).Rotation();
        SetControlRotation(FMath::RInterpTo(GetControlRotation(), Aim, DeltaTime, 14.f));
        RotationInput = FRotator::ZeroRotator;
    }
    else if (!LockTarget.IsExplicitlyNull())
    {
        LockTarget.Reset();
        OnLockChanged.Broadcast(false);
    }
    Super::UpdateRotation(DeltaTime);
}
