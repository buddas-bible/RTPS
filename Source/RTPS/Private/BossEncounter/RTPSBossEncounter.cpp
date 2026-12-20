#include "BossEncounter/RTPSBossEncounter.h"

#include "Animation/AnimInstance.h"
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
#include "PCGSubsystem.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

#if UE_BUILD_DEVELOPMENT
void RecordMeadowStart(ARTPSHero& Hero, ARTPSAshKnight& Knight);
#endif

ARTPSCombatCharacter::ARTPSCombatCharacter()
{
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
}

ARTPSHero::ARTPSHero()
{
    auto* Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
    Boom->SetupAttachment(GetRootComponent());
    Boom->TargetArmLength = 370.f;
    Boom->TargetOffset = FVector(0, 0, 85);
    Boom->SocketOffset = FVector(0, 60, 0);
    Boom->bUsePawnControlRotation = true;
    auto* Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
    Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
    Camera->SetFieldOfView(78.f);
}

ARTPSAshKnight::ARTPSAshKnight()
{
    AutoPossessAI = EAutoPossessAI::Disabled;
    GetCharacterMovement()->bRunPhysicsWithNoController = true;
}

ARTPSBossGameMode::ARTPSBossGameMode()
{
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
    State->AshKnight = Knight;
    State->bEncounterReady = true;
    UE_LOG(LogTemp, Display, TEXT("[BossMeadow] Ready in %s"), *World->GetMapName());
#if UE_BUILD_DEVELOPMENT
    if (!RTPSRuntimeTest::Directory().IsEmpty()) RecordMeadowStart(*Hero, *Knight);
#endif
}
