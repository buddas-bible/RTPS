#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSKnightPatterns.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Engine/DamageEvents.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/SpringArmComponent.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Grass/RTPSGrassCut.h"
#include "PCGSubsystem.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

#if UE_BUILD_DEVELOPMENT
void RecordMeadowStart(ARTPSHero& Hero, ARTPSAshKnight& Knight);
#endif

ARTPSCombatCharacter::ARTPSCombatCharacter()
{
    Combat = CreateDefaultSubobject<URTPSCombatSystem>(TEXT("Combat"));
    Attributes = CreateDefaultSubobject<URTPSCombatAttributes>(TEXT("CombatAttributes"));
    GetCapsuleComponent()->InitCapsuleSize(42.f, 96.f);
    GetMesh()->SetRelativeLocationAndRotation(FVector(0, 0, -96), FRotator(0, -90, 0));
    GetMesh()->SetRenderCustomDepth(true);
    bUseControllerRotationYaw = false;
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Body(
        TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
    static ConstructorHelpers::FClassFinder<UAnimInstance> Idle(
        TEXT("/Game/Characters/Mannequins/Animations/ABP_Manny.ABP_Manny_C"));
    GetMesh()->SetSkeletalMesh(Body.Object);
    GetMesh()->SetAnimInstanceClass(Idle.Class);
    GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    static ConstructorHelpers::FObjectFinder<UAnimSequence> Recoil(TEXT("/Game/BossEncounter/Animations/A_Recoil"));
    RecoilClip = Recoil.Object;
    Blade = CreateDefaultSubobject<URTPSBladeComponent>(TEXT("Blade"));
    Blade->SetupAttachment(GetMesh(), TEXT("hand_r"));
}

UAbilitySystemComponent* ARTPSCombatCharacter::GetAbilitySystemComponent() const
{
    return Combat;
}

void ARTPSCombatCharacter::BeginPlay()
{
    Combat->InitializeCombat(this);
    Super::BeginPlay();
}

void ARTPSCombatCharacter::InterruptActions()
{
    Blade->Interrupt();
    StopJumping();
    ConsumeMovementInputVector();
    GetCharacterMovement()->StopMovementImmediately();
    if (RecoilClip && !Combat->IsDead() && (Combat->IsStaggered() || Combat->IsGuardBroken()))
    {
        if (auto* Anim = GetMesh()->GetAnimInstance())
        {
            const float Duration = Combat->IsGuardBroken() ? RTPSStrike::BreakDuration : Combat->StaggerDuration;
            Anim->PlaySlotAnimationAsDynamicMontage(RecoilClip, TEXT("DefaultSlot"), .06f, .14f,
                RecoilClip->GetPlayLength() / Duration);
        }
    }
}

float ARTPSCombatCharacter::TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent,
    AController* EventInstigator, AActor* DamageCauser)
{
    if (!CanBeDamaged()) return 0.f;
    auto* Attacker = Cast<ARTPSCombatCharacter>(DamageCauser);
    if (!Attacker && EventInstigator) Attacker = Cast<ARTPSCombatCharacter>(EventInstigator->GetPawn());
    const bool bFire = DamageEvent.DamageTypeClass && DamageEvent.DamageTypeClass->IsChildOf(URTPSFireDamageType::StaticClass());
    const float Before = Attributes->GetHealth();
    if (!Combat->ApplyHit(Attacker, bFire ? ERTPSDamageKind::Fire : ERTPSDamageKind::Weapon, DamageAmount, 0.f))
        return 0.f;
    return Super::TakeDamage(Before - Attributes->GetHealth(), DamageEvent, EventInstigator, DamageCauser);
}

ARTPSHero::ARTPSHero()
{
    static ConstructorHelpers::FObjectFinder<UInputMappingContext> Context(TEXT("/Game/BossEncounter/Input/IMC_BossGameplay"));
    static ConstructorHelpers::FObjectFinder<UInputAction> MoveAsset(TEXT("/Game/BossEncounter/Input/IA_BossMove"));
    static ConstructorHelpers::FObjectFinder<UInputAction> LookAsset(TEXT("/Game/BossEncounter/Input/IA_BossLook"));
    static ConstructorHelpers::FObjectFinder<UInputAction> SprintAsset(TEXT("/Game/BossEncounter/Input/IA_BossSprint"));
    static ConstructorHelpers::FObjectFinder<UInputAction> RollAsset(TEXT("/Game/BossEncounter/Input/IA_BossRoll"));
    static ConstructorHelpers::FObjectFinder<UInputAction> LockAsset(TEXT("/Game/BossEncounter/Input/IA_BossLockOn"));
    static ConstructorHelpers::FObjectFinder<UInputAction> JumpAsset(TEXT("/Game/RTPS/Input/Action/IA_Jump"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> RollClip(TEXT("/Game/BossEncounter/Animations/A_HeroRoll"));
    static ConstructorHelpers::FObjectFinder<UInputAction> AttackAsset(TEXT("/Game/BossEncounter/Input/IA_BossAttack"));
    static ConstructorHelpers::FObjectFinder<UInputAction> RetryAsset(TEXT("/Game/BossEncounter/Input/IA_BossRetry"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> Slash(TEXT("/Game/BossEncounter/Animations/A_HeroSlash"));
    Blade->Equip(false, Slash.Object);
    static ConstructorHelpers::FObjectFinder<UInputAction> HeavyAsset(TEXT("/Game/BossEncounter/Input/IA_BossHeavy"));
    static ConstructorHelpers::FObjectFinder<UInputAction> SpinAsset(TEXT("/Game/BossEncounter/Input/IA_BossSpin"));
    static ConstructorHelpers::FObjectFinder<UInputAction> GuardAsset(TEXT("/Game/BossEncounter/Input/IA_BossGuard"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> GuardPose(TEXT("/Game/BossEncounter/Animations/A_HeroGuard"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> ChargePose(TEXT("/Game/BossEncounter/Animations/A_HeroCharge"));
    GuardClip = GuardPose.Object;
    ChargeClip = ChargePose.Object;
    GuardAction = GuardAsset.Object;
    SpinAction = SpinAsset.Object;
    HeavyAction = HeavyAsset.Object;
    AttackAction = AttackAsset.Object;
    RetryAction = RetryAsset.Object;
    GameplayContext = Context.Object;
    MoveAction = MoveAsset.Object;
    LookAction = LookAsset.Object;
    SprintAction = SprintAsset.Object;
    RollAction = RollAsset.Object;
    LockAction = LockAsset.Object;
    JumpAction = JumpAsset.Object;
    RollAnimation = RollClip.Object;
    GrassBend = CreateDefaultSubobject<URTPSMeadowBendComponent>(TEXT("GrassBend"));
    auto* Movement = GetCharacterMovement();
    Movement->bOrientRotationToMovement = true;
    Movement->RotationRate = FRotator(0, 720, 0);
    Movement->MaxWalkSpeed = 330.f;
    Movement->BrakingDecelerationWalking = 2500.f;
    Movement->AirControl = 0.35f;
    Movement->JumpZVelocity = 520.f;
    auto* Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
    Boom->SetupAttachment(GetRootComponent());
    Boom->TargetArmLength = 370.f;
    Boom->TargetOffset = FVector(0, 0, 85);
    Boom->SocketOffset = FVector(0, 60, 0);
    Boom->bUsePawnControlRotation = true;
    Boom->bDoCollisionTest = true;
    Boom->ProbeSize = 14.f;
    auto* Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
    Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
    Camera->SetFieldOfView(78.f);
}

ARTPSAshKnight::ARTPSAshKnight()
{
    Patterns = CreateDefaultSubobject<URTPSKnightPatternComponent>(TEXT("KnightPatterns"));
    static ConstructorHelpers::FObjectFinder<UAnimSequence> Cleave(TEXT("/Game/BossEncounter/Animations/A_KnightCleave"));
    Blade->Equip(true, Cleave.Object);
    AutoPossessAI = EAutoPossessAI::Disabled;
    GetCharacterMovement()->bRunPhysicsWithNoController = true;
}

ARTPSBossGameMode::ARTPSBossGameMode()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    Director=CreateDefaultSubobject<URTPSMeadowDirector>(TEXT("EnvironmentDirector"));
    HUDClass = ARTPSDuelHUD::StaticClass();
    DefaultPawnClass = ARTPSHero::StaticClass();
    PlayerControllerClass = ARTPSBossPlayerController::StaticClass();
    GameStateClass = ARTPSBossGameState::StaticClass();
}

AActor* ARTPSBossGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
    for (APlayerStart* Start : TActorRange<APlayerStart>(GetWorld()))
    {
        if (Start->PlayerStartTag == TEXT("MeadowHero")) return Start;
    }
    return nullptr;
}

void ARTPSBossGameMode::BeginPlay()
{
    Super::BeginPlay();
    RTPSGrassCut::ResetMeadowMask(*this);
    PrepareDeadline = GetWorld()->GetTimeSeconds() + 30.0;
    GetWorldTimerManager().SetTimer(PrepareTimer, this, &ThisClass::PrepareEncounter, 0.2f, true);
}

void ARTPSBossGameMode::PrepareEncounter()
{
    UWorld* World = GetWorld();
    auto* State = GetGameState<ARTPSBossGameState>();
    auto* PC = Cast<ARTPSBossPlayerController>(World->GetFirstPlayerController());
    auto* Hero = PC ? Cast<ARTPSHero>(PC->GetPawn()) : nullptr;
    auto* PCG = UPCGSubsystem::GetInstance(World);
    auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>();
    ARTPSAshKnight* Knight = nullptr;
    int32 KnightCount = 0;
    for (ARTPSAshKnight* Actor : TActorRange<ARTPSAshKnight>(World))
    {
        Knight = Actor;
        ++KnightCount;
    }

    const TCHAR* Missing = nullptr;
    if (!ChoosePlayerStart_Implementation(PC)) Missing = TEXT("hero_start");
    else if (!State || !Hero || !PC->IsLocalController()) Missing = TEXT("possession");
    else if (KnightCount != 1) Missing = TEXT("knight_count");
    else if (!Grid || !PCG || PCG->IsAnyGraphCurrentlyExecuting()) Missing = TEXT("pcg");
    else if (!Hero->GetCharacterMovement()->IsMovingOnGround() ||
             !Knight->GetCharacterMovement()->IsMovingOnGround()) Missing = TEXT("ground");
    else if (Grid->GetCellAtLocation(Hero->GetActorLocation()).InstanceCount == 0) Missing = TEXT("grass");

    if (Missing)
    {
        if (World->GetTimeSeconds() < PrepareDeadline) return;
        GetWorldTimerManager().ClearTimer(PrepareTimer);
        UE_LOG(LogTemp, Error, TEXT("[BossMeadow] Start failed at %s"), Missing);
        RTPSRuntimeTest::Emit(TEXT("world_failed"), {{TEXT("step"), Missing}});
        return;
    }

    GetWorldTimerManager().ClearTimer(PrepareTimer);
    const FVector Direction = (Knight->GetActorLocation() - Hero->GetActorLocation()).GetSafeNormal2D();
    Hero->SetActorRotation(Direction.Rotation());
    Knight->SetActorRotation((-Direction).Rotation());
    PC->SetControlRotation(FRotator(-7, Direction.Rotation().Yaw, 0));
    State->AttemptId = FGuid::NewGuid();
    State->Summary.Attempt=State->AttemptId;
    Hero->Combat->OnHealthDamage.AddWeakLambda(State,[State](float Damage)
    {
        if (State->Result==ERTPSDuelResult::Fighting) State->Summary.Damage+=Damage;
    });
    State->AshKnight = Knight;
    if (!Knight->Patterns->Initialize(*Hero,*State))
    {
        UE_LOG(LogTemp,Error,TEXT("[BossMeadow] Invalid DA_Encounter or DA_Pattern"));
        RTPSRuntimeTest::Emit(TEXT("world_failed"),{{TEXT("step"),TEXT("pattern_assets")}});
        return;
    }
    State->bEncounterReady = true;
    PC->InitializeMeadowHUD(*Hero, *Knight);
    Director->Initialize(*PC,*Hero,*State);
    if (World->URL.HasOption(TEXT("MeadowDemo")) && GetNetMode()==NM_Standalone)
        PC->OpenDemoTitle();
    UE_LOG(LogTemp, Display, TEXT("[BossMeadow] Ready in %s"), *World->GetMapName());
#if UE_BUILD_DEVELOPMENT
    if (!RTPSRuntimeTest::Directory().IsEmpty()) RecordMeadowStart(*Hero, *Knight);
    extern void StartKnightPatternProbe(ARTPSBossGameMode&);
    StartKnightPatternProbe(*this);
    extern void StartBladeFireProbe(ARTPSBossGameMode&);
    StartBladeFireProbe(*this);
    extern void StartMeadowFireProbe(ARTPSBossGameMode&);
    StartMeadowFireProbe(*this);
    extern void StartMeadowDemoTests(ARTPSBossPlayerController&);
    StartMeadowDemoTests(*PC);
#endif
}
