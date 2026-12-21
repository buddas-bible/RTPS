#include "BossEncounter/RTPSBladeComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSGrassCut.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraSystem.h"
#include "UObject/ConstructorHelpers.h"

URTPSBladeComponent::URTPSBladeComponent(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    PrimaryComponentTick.TickGroup = TG_PostPhysics;
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> FX(TEXT("/Game/Materials/NS_GrassCutPieces"));
    Pieces = FX.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Steel(TEXT("/Game/BossEncounter/Materials/M_Blade"));
    SetMaterial(0, Steel.Object);
}

void URTPSBladeComponent::Equip(bool bGreatsword, UAnimSequence* Clip)
{
    bHeavy = bGreatsword;
    Swing = Clip;
}

void URTPSBladeComponent::BeginPlay()
{
    Super::BeginPlay();
    // Palm center and blade axis in Manny's hand_r frame, shared by both slash clips.
    SetRelativeLocationAndRotation(FVector(-5.00066, 0, 0),
        FQuat(-.453982402, .118580502, -.882389708, .035029240).GetNormalized());
    Guard = bHeavy ? 12.f : 10.f;
    Length = bHeavy ? 136.f : 106.f;
    HalfWidth = bHeavy ? 6.f : 3.5f;
    BuildSword();
    AddTickPrerequisiteComponent(GetAttachParent());
}

bool URTPSBladeComponent::StartSwing()
{
    auto* Owner = CastChecked<ARTPSCombatCharacter>(GetOwner());
    auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    auto* Anim = Owner->GetMesh()->GetAnimInstance();
    if (!Swing || !Anim || bAttacking || !State || !State->bEncounterReady ||
        State->Result != ERTPSDuelResult::Fighting || !Owner->GetCharacterMovement()->IsMovingOnGround() ||
        !Owner->Combat->CanAct()) return false;
    Montage = Anim->PlaySlotAnimationAsDynamicMontage(Swing, TEXT("DefaultSlot"), .10f, .14f);
    if (!Montage) return false;
    if (!Owner->Combat->TryPayAction(ERTPSActionCost::Attack))
    {
        Anim->Montage_Stop(0, Montage);
        Montage = nullptr;
        return false;
    }
    AttackId = ++State->LastAttackId;
    HitTargets.Reset();
    Samples = Contacts = DamageEvents = GrassRoots = GrassPieces = 0;
    FirstRoot = LastTip = FVector::ZeroVector;
    PoseError = 0;
    bInterrupted = false;
    bAttacking = true;
    StartPose = Owner->GetActorTransform();
    LastPosition = 0;
    FOnMontageBlendingOutStarted EndSwing;
    EndSwing.BindUObject(this, &ThisClass::BlendOut);
    Anim->Montage_SetBlendingOutDelegate(EndSwing, Montage);
    SetComponentTickEnabled(true);
    return true;
}

void URTPSBladeComponent::BlendOut(UAnimMontage* Clip, bool bWasInterrupted)
{
    // Montage_IsPlaying also returns false on a natural blend. Use the engine's reason.
    if (!bAttacking || Clip != Montage) return;
    Montage = nullptr;
    Finish(bWasInterrupted);
}

void URTPSBladeComponent::Interrupt()
{
    if (bAttacking) Finish(true);
}

void URTPSBladeComponent::Finish(bool bCancel)
{
    bAttacking = false;
    bInterrupted = bCancel;
    SetComponentTickEnabled(false);
    auto* Anim = CastChecked<ARTPSCombatCharacter>(GetOwner())->GetMesh()->GetAnimInstance();
    if (bCancel && Anim && Montage) Anim->Montage_Stop(.08f, Montage);
    Montage = nullptr;
    HitTargets.Reset();
    if (!RTPSRuntimeTest::Directory().IsEmpty())
    {
        RTPSRuntimeTest::Emit(TEXT("weapon_trace"), {
            {TEXT("attempt_id"), GetWorld()->GetGameState<ARTPSBossGameState>()->AttemptId.ToString()},
            {TEXT("attack_id"), LexToString(AttackId)}, {TEXT("attacker"), GetOwner()->GetName()},
            {TEXT("samples"), LexToString(Samples)}, {TEXT("contacts"), LexToString(Contacts)},
            {TEXT("interrupted"), LexToString(bCancel)}});
    }
}

// Sample the animated hand chain in the active montage clip. A fixed timeline keeps
// a 30 Hz client from cutting corners on the same swing played at 120 Hz.
FTransform URTPSBladeComponent::Sample(float Time) const
{
    const FReferenceSkeleton& Ref = Swing->GetSkeleton()->GetReferenceSkeleton();
    FTransform Pose = GetRelativeTransform();
    const FAnimExtractContext Context(static_cast<double>(Time), false);
    for (int32 Bone = Ref.FindBoneIndex(GetAttachSocketName()); Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone))
    {
        FTransform Local;
        Swing->GetBoneTransform(Local, FSkeletonPoseBoneIndex(Bone), Context, false);
        Pose *= Local;
    }
    return Pose * GetAttachParent()->GetComponentTransform();
}

void URTPSBladeComponent::TickComponent(float Dt, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
    Super::TickComponent(Dt, TickType, TickFunction);
    if (!bAttacking) return;
    auto* Owner = CastChecked<ARTPSCombatCharacter>(GetOwner());
    auto* Anim = Owner->GetMesh()->GetAnimInstance();
    if (!Owner->Combat->CanAct() || !Anim || !Anim->Montage_IsPlaying(Montage) ||
        FVector::DistSquared(Owner->GetActorLocation(), StartPose.GetLocation()) > FMath::Square(55.f) ||
        Owner->GetActorQuat().AngularDistance(StartPose.GetRotation()) > .65)
    {
        Interrupt();
        return;
    }
    const float Position = Anim->Montage_GetPosition(Montage);
    const float Open = bHeavy ? .55f : .25f;
    const float Close = bHeavy ? .95f : .55f;
    if (Position < LastPosition) { Interrupt(); return; }
    if (Position >= Open && LastPosition < Close)
    {
        if (!Samples) PreviousEdge = Sample(Open);
        TArray<FRTPSBladePath> Paths;
        const int32 Count = FMath::RoundToInt((Close - Open) * 120.f);
        while (Samples < Count && Open + (Samples + 1) / 120.f <= Position + UE_KINDA_SMALL_NUMBER)
        {
            const FTransform Edge = Sample(Open + (++Samples) / 120.f);
            Trace(PreviousEdge, Edge, Paths);
            PreviousEdge = Edge;
        }
        if (Position < Close)
        {
            // Compare the extracted blade tip with the actual attached mesh in this frame.
            const FVector Tip(Length, 0, 0);
            PoseError = FMath::Max(PoseError, float(FVector::Distance(
                GetComponentTransform().TransformPosition(Tip), Sample(Position).TransformPosition(Tip))));
        }
        if (!Paths.IsEmpty()) Resolve(Paths);
    }
    LastPosition = Position;
}

void URTPSBladeComponent::Trace(const FTransform& From, const FTransform& To, TArray<FRTPSBladePath>& Paths)
{
    const int32 Steps = FMath::CeilToInt((Length - Guard) / HalfWidth);
    const float Scale = To.GetMaximumAxisScale();
    for (int32 I = 0; I <= Steps; ++I)
    {
        const FVector Point(FMath::Lerp(Guard, Length, float(I) / Steps), 0, 0);
        Paths.Add({From.TransformPosition(Point), To.TransformPosition(Point), HalfWidth * Scale});
    }
    LastTip = Paths.Last().End;
}

void URTPSBladeComponent::Resolve(TConstArrayView<FRTPSBladePath> Paths)
{
    auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    auto* Mode = GetWorld()->GetAuthGameMode<ARTPSBossGameMode>();
    if (!State || !Mode || State->Result != ERTPSDuelResult::Fighting) return;
    auto* Owner = CastChecked<ARTPSCombatCharacter>(GetOwner());
    ARTPSCombatCharacter* Target = bHeavy ? Cast<ARTPSCombatCharacter>(UGameplayStatics::GetPlayerPawn(this, 0))
                                         : State->AshKnight.Get();
    FBox SweepBounds(ForceInit);
    for (const auto& Path : Paths)
    {
        SweepBounds += Path.Start;
        SweepBounds += Path.End;
    }
    if (IsValid(Target) && !Target->Combat->IsDead())
    {
        auto* Capsule = Target->GetCapsuleComponent();
        const FVector Center = Capsule->GetComponentLocation();
        const FVector Axis = Capsule->GetUpVector() * Capsule->GetScaledCapsuleHalfHeight_WithoutHemisphere();
        for (const auto& Path : Paths)
        {
            FVector EdgePoint, TargetPoint;
            FMath::SegmentDistToSegmentSafe(Path.Start, Path.End, Center - Axis, Center + Axis, EdgePoint, TargetPoint);
            if (FVector::DistSquared(EdgePoint, TargetPoint) > FMath::Square(Path.Radius + Capsule->GetScaledCapsuleRadius())) continue;
            ++Contacts;
            if (!HitTargets.Contains(Target))
            {
                HitTargets.Add(Target);
                Mode->QueueStrike(Owner, Target, AttackId);
            }
        }
    }

    TArray<FRTPSGrassCutPiece> Cut;
    const int32 Spawned = RTPSGrassCut::Capture(*Owner, Pieces, Cut, SweepBounds.GetCenter(),
        SweepBounds.GetExtent().Size2D() + Paths[0].Radius, Paths);
    if (!Cut.IsEmpty() && GrassRoots == 0) FirstRoot = Cut[0].Stump[0];
    GrassRoots += Cut.Num();
    GrassPieces += Spawned;
    if (!Cut.IsEmpty() && !RTPSRuntimeTest::Directory().IsEmpty())
        RTPSRuntimeTest::Emit(TEXT("grass_cut"), {{TEXT("attempt_id"), State->AttemptId.ToString()},
            {TEXT("attack_id"), LexToString(AttackId)}, {TEXT("roots"), LexToString(Cut.Num())},
            {TEXT("pieces"), LexToString(Spawned)}});
}
