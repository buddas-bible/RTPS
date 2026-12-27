#include "BossEncounter/RTPSBladeComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSGrassCut.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "BossEncounter/RTPSBladeEmbers.h"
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
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> HeatFX(TEXT("/Game/BossEncounter/Materials/M_KnightEmber"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> ArmorFX(TEXT("/Game/BossEncounter/Materials/M_AshFissures"));
    static ConstructorHelpers::FObjectFinder<USoundBase> Cue(TEXT("/Game/BossEncounter/Audio/S_KnightDraw"));
    EmberMaterial=HeatFX.Object;
    Fissures=ArmorFX.Object;
    DrawSound=Cue.Object;
    using E = ERTPSStrike;
    const auto AddClip = [this](E Key, const TCHAR* Path)
    {
        ConstructorHelpers::FObjectFinder<UAnimSequence> Asset(Path);
        Moves.Add(Key, Asset.Object);
    };
    AddClip(E::ReturnCut, TEXT("/Game/BossEncounter/Animations/A_HeroReturn"));
    AddClip(E::Finisher, TEXT("/Game/BossEncounter/Animations/A_HeroFinish"));
    AddClip(E::Heavy, TEXT("/Game/BossEncounter/Animations/A_HeroHeavy"));
    AddClip(E::Spin, TEXT("/Game/BossEncounter/Animations/A_HeroSpin"));
    AddClip(E::Smash, TEXT("/Game/BossEncounter/Animations/A_KnightSmash"));
}

void URTPSBladeComponent::Equip(bool bGreatsword, UAnimSequence* Clip)
{
    bHeavy = bGreatsword;
    PrimaryClip = Clip;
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

bool URTPSBladeComponent::SetEquipped(bool bNewEquipped)
{
    if (bAttacking) return false;
    if (bNewEquipped==bEquipped) return true;
    if (bNewEquipped)
    {
        auto* Hand=CastChecked<ARTPSCombatCharacter>(GetOwner())->GetMesh();
        if (!AttachToComponent(Hand,FAttachmentTransformRules::KeepRelativeTransform,TEXT("hand_r"))) return false;
        BuildSword();
        AddTickPrerequisiteComponent(Hand);
    }
    else
    {
        Interrupt();
        bQueuedLight=false;
        HitTargets.Reset();
        RemoveTickPrerequisiteComponent(GetAttachParent());
        ClearAllMeshSections();
        DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
    }
    SetComponentTickEnabled(false);
    bEquipped = bNewEquipped;
    SetVisibility(bEquipped);
    return true;
}

bool URTPSBladeComponent::CanCancel() const
{
    return !bAttacking || RTPSStrike::CanCancel(Strike, LastPosition);
}

bool URTPSBladeComponent::RequestLight()
{
    if (!bAttacking) return StartSwing(ERTPSStrike::Light);
    if (bQueuedLight || !RTPSStrike::CanChain(Strike, LastPosition)) return false;
    bQueuedLight = true;
    return true;
}

void URTPSBladeComponent::AdvanceChain()
{
    if (!bAttacking || !bQueuedLight || !CanCancel()) return;
    const auto Next = Strike == ERTPSStrike::Light ? ERTPSStrike::ReturnCut : ERTPSStrike::Finisher;
    bQueuedLight = false;
    if (CastChecked<ARTPSCombatCharacter>(GetOwner())->Attributes->GetStamina() < RTPSStrike::Get(Next).Cost)
        return;
    Finish(false);
    StartSwing(Next);
}

bool URTPSBladeComponent::StartSwing(ERTPSStrike Type)
{
    using E = ERTPSStrike;
    if (!bEquipped || bAttacking || bHeavy != (Type>=E::Cleave)) return false;
    const auto Spec = RTPSStrike::Get(Type);
    E Clip = Type;
    if (Type==E::KnightSpin) Clip=E::Spin;
    if (Type==E::FlameSmash || Type==E::LeapSlam) Clip=E::Smash;
    if (Type==E::Charged) Clip=E::Heavy;
    Swing = (Clip==E::Light || Clip==E::Cleave || Clip==E::FlameCleave) ? PrimaryClip : Moves.FindRef(Clip);
    auto* Owner = CastChecked<ARTPSCombatCharacter>(GetOwner());
    auto* State = GetWorld()->GetGameState<ARTPSBossGameState>();
    auto* Anim = Owner->GetMesh()->GetAnimInstance();
    if (!Swing || !Anim || !State || !State->bEncounterReady || State->bLayoutEditing || State->bTransitioning || Owner->Combat->IsGuarding() ||
        Owner->Attributes->GetStamina() < Spec.Cost ||
        State->Result != ERTPSDuelResult::Fighting || !Owner->GetCharacterMovement()->IsMovingOnGround() ||
        !Owner->Combat->CanAct()) return false;
    // A charged release already holds the raised pose. Skip the lifting portion.
    const float Skip = Type == ERTPSStrike::Charged ? .30f : 0.f;
    Montage = Anim->PlaySlotAnimationAsDynamicMontage(Swing, TEXT("DefaultSlot"), .08f, .14f, 1.f, 1, -1.f, Skip);
    if (!Montage) return false;
    if (!Owner->Combat->SpendStamina(Spec.Cost))
    {
        Anim->Montage_Stop(0, Montage);
        Montage = nullptr;
        return false;
    }
    Strike = Type;
    bParryable = Spec.bParryable;
    bCounter = Strike == ERTPSStrike::Light && Owner->Combat->ConsumeCounter();
    bQueuedLight = false;
    PressureCount = 0;
    PressurePoint = PressureDirection = FVector::ZeroVector;
    if (bHeavy) State->bInCombat = true;
    AttackId = ++State->LastAttackId;
    BeginTrace();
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

// The moving attacks sweep the actual hand-mounted blade between successive
// movement samples. Stationary montages retain their teleport rejection guard.
bool URTPSBladeComponent::BeginRush(ERTPSStrike Type, const FVector& Direction)
{
    auto* Owner=CastChecked<ARTPSAshKnight>(GetOwner());
    auto* State=GetWorld()->GetGameState<ARTPSBossGameState>();
    if (!State || State->bTransitioning || bAttacking || !Owner->Combat->SpendStamina(RTPSStrike::Get(Type).Cost)) return false;
    Strike=Type;
    AttackId=++State->LastAttackId;
    BeginTrace();
    bCounter=bInterrupted=false;
    bRushing=bAttacking=true;
    HitTargets.Reset();
    Samples=Contacts=DamageEvents=PressureCount=GrassRoots=GrassPieces=0;
    LastPosition=0;
    GripRotation=GetRelativeRotation().Quaternion();
    if (Type!=ERTPSStrike::Shoulder)
    {
        SetWorldRotation(Type==ERTPSStrike::Thrust ? Direction.Rotation() : DragRotation(Direction,0));
        PreviousEdge=GetComponentTransform();
    }
    StartPose=Owner->GetActorTransform();
    return true;
}

void URTPSBladeComponent::SampleRush(const FVector& Direction)
{
    if (!bRushing || Strike==ERTPSStrike::Shoulder) return;
    FRotator Aim=Direction.Rotation();
    if (Strike==ERTPSStrike::DragRush)
    {
        const float Pull=FMath::SmoothStep(.50f,.78f,LastPosition);
        Aim=DragRotation(Direction,Pull);
    }
    SetWorldRotation(Aim);
    if (FVector::DistSquared(GetComponentLocation(),PreviousEdge.GetLocation())>FMath::Square(110.f)) { Interrupt(); return; }
    TArray<FRTPSBladePath> Paths;
    ++Samples;
    Trace(PreviousEdge,GetComponentTransform(),Paths);
    PreviousEdge=GetComponentTransform();
    Resolve(Paths);
}

void URTPSBladeComponent::EndRush()
{
    if (bRushing) Finish(false);
}

void URTPSBladeComponent::BlendOut(UAnimMontage* Clip, bool bWasInterrupted)
{
    // Montage_IsPlaying also returns false on a natural blend. Use the engine's reason.
    if (!bAttacking || Clip != Montage) return;
    Montage = nullptr;
    // A long frame can advance the montage past the entire hit window before
    // TG_PostPhysics. Only a natural blend is allowed to drain missing samples.
    if (!bWasInterrupted && LastPosition < RTPSStrike::Get(Strike).Close)
    {
        bFinishAfterSweep=true;
        SetComponentTickEnabled(true);
        return;
    }
    Finish(bWasInterrupted);
}

void URTPSBladeComponent::Interrupt()
{
    EndTelegraph();
    if (bAttacking) Finish(true);
}

void URTPSBladeComponent::Finish(bool bCancel)
{
    bFinishAfterSweep=false;
    if (bRushing) SetRelativeRotation(GripRotation);
    bRushing=false;
    bAttacking = false;
    bQueuedLight = false;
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
            {TEXT("strike"), UEnum::GetValueAsString(Strike)}, {TEXT("counter"), LexToString(bCounter)},
            {TEXT("pressure"), LexToString(PressureCount)},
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
    if (!Owner->Combat->CanAct() || !Anim || (!bFinishAfterSweep && !Anim->Montage_IsPlaying(Montage)) ||
        FVector::DistSquared(Owner->GetActorLocation(), StartPose.GetLocation()) > FMath::Square(55.f) ||
        Owner->GetActorQuat().AngularDistance(StartPose.GetRotation()) > .65)
    {
        Interrupt();
        return;
    }
    const auto Spec = RTPSStrike::Get(Strike);
    const float Open = Spec.Open;
    const float Close = Spec.Close;
    const float Position = bFinishAfterSweep ? Close : Anim->Montage_GetPosition(Montage);
    if (Position < LastPosition) { Interrupt(); return; }
    if (Position >= Open && LastPosition < Close)
    {
        if (!Samples) PreviousEdge = Sample(Open);
        TArray<FRTPSBladePath> Paths;
        const int32 Count = FMath::CeilToInt((Close - Open) * 120.f - UE_KINDA_SMALL_NUMBER);
        while (Samples < Count)
        {
            const float Time=FMath::Min(Close,Open+(Samples+1)/120.f);
            if (Time>Position+UE_KINDA_SMALL_NUMBER) break;
            ++Samples;
            const FTransform Edge = Sample(Time);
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
    if (bFinishAfterSweep) Finish(false);
}

void URTPSBladeComponent::Trace(const FTransform& From, const FTransform& To, TArray<FRTPSBladePath>& Paths)
{
    const int32 Steps = FMath::CeilToInt((Length - Guard) / HalfWidth);
    const float Scale = To.GetMaximumAxisScale();
    const auto Window=RTPSStrike::Get(Strike);
    const float SampleTime=bRushing ? LastPosition : FMath::Min(Window.Close,Window.Open+Samples/120.f);
    for (int32 I = 0; I <= Steps; ++I)
    {
        const FVector Point(FMath::Lerp(Guard, Length, float(I) / Steps), 0, 0);
        Paths.Add({From.TransformPosition(Point), To.TransformPosition(Point), HalfWidth * Scale, SampleTime});
    }
    LastTip = Paths.Last().End;
    if (bFlaming) SweepTip(Paths.Last());
    ApplyPressure(Paths.Last().Start, LastTip);
}

void URTPSBladeComponent::ApplyPressure(const FVector& From, const FVector& To)
{
    const auto Spec = RTPSStrike::Get(Strike);
    // Stamp laterally at 30 Hz of clip time. A descending slam only stamps once,
    // when the tip first comes within 32 cm of the ground beneath the tip.
    if (Spec.bSlam ? (PressureCount > 0 || To.Z >= From.Z) : (Samples % 4 != 0)) return;
    FVector Ground;
    if (!GroundAt(To,Ground) || To.Z-Ground.Z > (Spec.bSlam ? 32 : 95) || To.Z-Ground.Z < -45) return;
    auto* Hero = Cast<ARTPSHero>(UGameplayStatics::GetPlayerPawn(this, 0));
    if (!Hero || !Hero->GrassBend) return;
    const FVector Dir = Spec.bSlam ? FVector::ZeroVector : (To - From).GetSafeNormal2D();
    if (!Spec.bSlam && Dir.IsNearlyZero()) return;
    PressurePoint = To;
    PressureDirection = Dir;
    Hero->GrassBend->PushGrass(To, Dir, Spec.PressureRadius, Spec.bSlam ? 1.f : .78f);
    ++PressureCount;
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
                if (!RTPSRuntimeTest::Directory().IsEmpty())
                {
                    const auto Window=RTPSStrike::Get(Strike);
                    RTPSRuntimeTest::Emit(TEXT("blade_hit"),{{TEXT("attempt_id"),State->AttemptId.ToString()},
                        {TEXT("attack_id"),LexToString(AttackId)},{TEXT("time"),LexToString(Path.SampleTime)},
                        {TEXT("open"),LexToString(Window.Open)},{TEXT("close"),LexToString(Window.Close)}});
                }
            }
        }
    }

    TArray<FRTPSGrassCutPiece> Cut;
    const int32 Spawned = RTPSGrassCut::Capture(*Owner, Pieces, Cut, SweepBounds.GetCenter(),
        SweepBounds.GetExtent().Size2D() + Paths[0].Radius, Paths,
        [this](FVector Root){ if (bFlaming) Heat(Root,false); });
    for (const auto& Piece : Cut)
        if (Piece.bIgnited && Piece.Fuel>0) ++BurningPieces;
    if (!Cut.IsEmpty() && GrassRoots == 0) FirstRoot = Cut[0].Stump[0];
    GrassRoots += Cut.Num();
    GrassPieces += Spawned;
    if (!Cut.IsEmpty() && !RTPSRuntimeTest::Directory().IsEmpty())
    {
        RTPSRuntimeTest::Emit(TEXT("grass_cut"), {{TEXT("attempt_id"), State->AttemptId.ToString()},
            {TEXT("attack_id"), LexToString(AttackId)}, {TEXT("roots"), LexToString(Cut.Num())},
            {TEXT("pieces"), LexToString(Spawned)}});
#if UE_BUILD_DEVELOPMENT
        // Resolve batches depend on the frame, and Capture enumerates by spatial query,
        // not time of contact. Keep all world roots at double round-trip precision.
        if ((Strike == ERTPSStrike::Cleave || Strike == ERTPSStrike::FlameCleave) &&
            FParse::Param(FCommandLine::Get(), TEXT("RTPSBladeFireTest")))
        {
            TArray<FString> Positions;
            Positions.Reserve(Cut.Num());
            for (const auto& Piece : Cut)
            {
                const FVector& P = Piece.Stump[0];
                Positions.Add(FString::Printf(TEXT("%.17g,%.17g,%.17g"), P.X, P.Y, P.Z));
            }
            RTPSRuntimeTest::Emit(TEXT("blade_roots"), {
                {TEXT("attempt_id"), State->AttemptId.ToString()}, {TEXT("attack_id"), LexToString(AttackId)},
                {TEXT("strike"), UEnum::GetValueAsString(Strike)}, {TEXT("through_sample"), LexToString(Samples)},
                {TEXT("count"), LexToString(Cut.Num())}, {TEXT("xyz_cm"), FString::Join(Positions, TEXT(";"))}});
        }
#endif
    }
}
