#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Game/RTPSRuntimeTest.h"

namespace KnightAI
{
    using E = ERTPSStrike;
    using S = ERTPSPatternState;
}

bool URTPSKnightPatterns::IsUsable() const
{
    TSet<ERTPSStrike> Unique;
    for (const auto& P : Patterns)
    {
        if (P.Strike<ERTPSStrike::Cleave || P.Strike>ERTPSStrike::DragRush || Unique.Contains(P.Strike) ||
            P.NearCm<0 || P.FarCm<=P.NearCm || P.HalfAngle<=0 || P.HalfAngle>180 ||
            P.TrackUntil<0 || P.Windup<P.TrackUntil || P.Recovery<=0 || P.Weight<=0 ||
            P.Phase<0 || P.Phase>2 || (RTPSStrike::Flame(P.Strike) && P.Phase!=2)) return false;
        Unique.Add(P.Strike);
    }
    return Unique.Num()==9;
}

int32 URTPSKnightPatterns::Choose(FRandomStream& RNG, int32 Phase, float Distance, float Angle, int32 Last) const
{
    TArray<int32,TInlineAllocator<10>> Options;
    float Total=0;
    int32 Fallback=INDEX_NONE;
    for (int32 I=0; I<Patterns.Num(); ++I)
    {
        const auto& P=Patterns[I];
        if ((P.Phase && P.Phase!=Phase) || Distance<P.NearCm || Distance>P.FarCm ||
            FMath::Abs(Angle)>P.HalfAngle || P.Weight<=0) continue;
        if (I==Last) { Fallback=I; continue; }
        Options.Add(I);
        Total+=P.Weight;
    }
    if (!Options.Num()) return Fallback;
    float Ticket=RNG.FRand()*Total;
    for (int32 I : Options)
    {
        Ticket-=Patterns[I].Weight;
        if (Ticket<0) return I;
    }
    return Options.Last();
}

bool URTPSKnightPatternComponent::Initialize(ARTPSHero& Player, ARTPSBossGameState& Game)
{
    Knight=CastChecked<ARTPSAshKnight>(GetOwner());
    Hero=&Player;
    State=&Game;
    Definition=LoadObject<URTPSKnightEncounter>(nullptr,TEXT("/Game/BossEncounter/Patterns/DA_Encounter.DA_Encounter"));
    if (!Definition || !Definition->PatternSet || !Definition->PatternSet->IsUsable()) return false;
    Stream.Initialize(Definition->Seed);
    Knight->Combat->GetGameplayAttributeValueChangeDelegate(URTPSCombatAttributes::GetHealthAttribute())
        .AddUObject(this,&ThisClass::ObserveHealth);
    return true;
}

void URTPSKnightPatternComponent::ObserveHealth(const FOnAttributeChangeData& Change)
{
    LowestHP=FMath::Min(LowestHP,FMath::Max(0.f,Change.NewValue)/Knight->Attributes->GetMaxHealth());
}

void URTPSKnightPatternComponent::Record(const TCHAR* Event, const TCHAR* Reason)
{
    if (RTPSRuntimeTest::Directory().IsEmpty()) return;
    RTPSRuntimeTest::Emit(Event,{{TEXT("attempt_id"),State->AttemptId.ToString()},
        {TEXT("seq"),LexToString(++Sequence)},{TEXT("seconds"),LexToString(GetWorld()->GetTimeSeconds())},
        {TEXT("reason"),Reason},{TEXT("phase"),LexToString(State->BossPhase)},
        {TEXT("hp"),LexToString(Knight->Attributes->GetHealth())},{TEXT("critical"),LexToString(bCritical)},
        {TEXT("pattern"),UEnum::GetValueAsString(Current)},{TEXT("pattern_no"),LexToString(PatternsStarted)},
        {TEXT("parryable"),LexToString(Active.bParryable)},{TEXT("distance"),LexToString(Hero->GetDistanceTo(Knight))}});
}

void URTPSKnightPatternComponent::Enter(ERTPSPatternState NewStage)
{
    Stage=NewStage;
    Since=GetWorld()->GetTimeSeconds();
}

void URTPSKnightPatternComponent::Face(float Dt)
{
    FRotator R=Knight->GetActorRotation();
    const float Desired=(Hero->GetActorLocation()-Knight->GetActorLocation()).Rotation().Yaw;
    R.Yaw=FMath::FixedTurn(R.Yaw,Desired,Definition->TurnSpeed*Dt);
    Knight->SetActorRotation(R);
}

void URTPSKnightPatternComponent::Start(int32 Index,const TCHAR* Reason)
{
    Active=Definition->PatternSet->Patterns[Index];
    Previous=Index;
    Current=Active.Strike;
    ++PatternsStarted;
    bTargetLocked=bShoulderHit=false;
    bPending=true;
    Knight->GetCharacterMovement()->StopMovementImmediately();
    Enter(ERTPSPatternState::Windup);
    Knight->Blade->Telegraph(Current,Active.Windup);
    Record(TEXT("pattern_started"),Reason);
}

void URTPSKnightPatternComponent::Cancel(const TCHAR* Reason)
{
    if (bPending || Knight->Blade->bAttacking || bFollowUp) Record(TEXT("attack_cancelled"),Reason);
    Knight->Blade->Interrupt();
    if (auto* Mode=GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()) Mode->CancelKnightStrikes();
    Knight->ConsumeMovementInputVector();
    Knight->GetCharacterMovement()->StopMovementImmediately();
    bPending=bFollowUp=bTargetLocked=false;
    ReadyAt=GetWorld()->GetTimeSeconds()+.45;
    Enter(ERTPSPatternState::Recovery);
}

void URTPSKnightPatternComponent::Stop(const TCHAR* Reason)
{
    Cancel(Reason);
    Knight->Blade->SetFlaming(false);
    State->bTransitioning=false;
    Enter(ERTPSPatternState::Stopped);
}

void URTPSKnightPatternComponent::Gust(const TCHAR* Reason)
{
    Hero->GrassBend->PushGrass(Knight->GetActorLocation(),FVector::ZeroVector,515.f,1.f);
    NextGust=GetWorld()->GetTimeSeconds()+(bCritical ? Definition->CriticalGustSeconds : Definition->GustSeconds);
    ++GustCount;
    Record(TEXT("gust"),Reason);
}

void URTPSKnightPatternComponent::FinishTransition()
{
    if (!State || !State->bTransitioning || State->Result!=ERTPSDuelResult::Fighting ||
        Knight->Combat->IsDead() || Hero->Combat->IsDead()) return;
    State->bTransitioning=false;
    State->BossPhase=2;
    bCritical=Knight->Attributes->GetHealth()<=.20f*Knight->Attributes->GetMaxHealth();
    ++State->PhaseChanges;
    Previous=INDEX_NONE;
    Knight->Blade->SetFlaming(true);
    State->OnPhaseChanged.Broadcast(2);
    Record(TEXT("phase_changed"),TEXT("first_half_health_crossing"));
    // The cinematic already applied the one-shot pressure pulse.
    NextGust=GetWorld()->GetTimeSeconds()+(bCritical ? Definition->CriticalGustSeconds : Definition->GustSeconds);
}

void URTPSKnightPatternComponent::Recover()
{
    bPending=false;
    bTargetLocked=false;
    const float Chance=bCritical ? Definition->CriticalChainChance : Definition->ChainChance;
    bFollowUp=!bFollowUp && Stream.FRand()<Chance;
    ReadyAt=GetWorld()->GetTimeSeconds()+(bFollowUp ? .12f : Active.Recovery);
    Enter(ERTPSPatternState::Recovery);
    Record(TEXT("pattern_finished"),bFollowUp ? TEXT("chain_ready") : TEXT("recovery"));
}

void URTPSKnightPatternComponent::Strike()
{
    if (!Knight->Blade->StartSwing(Current)) { Cancel(TEXT("strike_unavailable")); return; }
    Knight->Blade->bParryable=Active.bParryable;
    Enter(ERTPSPatternState::Striking);
    Record(TEXT("pattern_committed"),TEXT("montage"));
}

void URTPSKnightPatternComponent::StepRush(float Dt)
{
    using namespace KnightAI;
    auto* Blade=Knight->Blade.Get();
    if (!Blade->bAttacking) { Cancel(TEXT("interrupted")); return; }
    const float Close=RTPSStrike::Get(Current).Close;
    const float Speed=Current==E::Shoulder ? 585.f : Current==E::Thrust ? 980.f : 1270.f;
    // Limit displacement per sweep, including on a hitch. Stop the drag before the final draw.
    const float Until=FMath::Min(Close,Blade->LastPosition+Dt);
    while (Blade->LastPosition<Until)
    {
        const float End=FMath::Min(Until,Blade->LastPosition+1.f/90.f);
        const float Delta=End-Blade->LastPosition;
        Blade->LastPosition=End;
        FHitResult Hit;
        if (Current!=E::DragRush || End<=.54f)
            Knight->GetCharacterMovement()->SafeMoveUpdatedComponent(Heading*(Delta*Speed),Knight->GetActorQuat(),true,Hit);
        if (Current==E::Shoulder)
        {
            if (!bShoulderHit && Hit.GetActor()==Hero)
            {
                bShoulderHit=true;
                ++Blade->Contacts;
                GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()->QueueStrike(Knight,Hero,Blade->AttackId);
            }
        }
        else Blade->SampleRush(Heading);
        if (!Blade->bAttacking) { Cancel(TEXT("rush_discontinuity")); return; }
    }
    if (Until>=Close)
    {
        Blade->EndRush();
        Recover();
    }
}

void URTPSKnightPatternComponent::Advance(float Dt)
{
    using namespace KnightAI;
    if (!Definition || Stage==S::Stopped || State->bLayoutEditing || State->bTransitioning) return;
    const double Now=GetWorld()->GetTimeSeconds();
    auto* Movement=Knight->GetCharacterMovement();
    const FVector Offset=Hero->GetActorLocation()-Knight->GetActorLocation();
    const float Range=Offset.Size2D();
    const float Health=Knight->Attributes->GetHealth()/Knight->Attributes->GetMaxHealth();
    if (!State->bInCombat && Range>Definition->EngageCm && LowestHP>=1) return;
    State->bInCombat=true;
    auto* Director=GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()->Director.Get();
    if (Director->Meet()) return;

    // Called after this frame's damage and death arbitration, never in a GAS callback.
    if (State->BossPhase==1 && LowestHP<=.5f)
    {
        State->bTransitioning=true;
        Cancel(TEXT("phase_transition"));
        Hero->InterruptActions();
        Director->Ignite();
        return;
    }
    const bool Critical=State->BossPhase==2 && Health<=.20f;
    if (Critical && !bCritical) NextGust=FMath::Min(NextGust,Now+Definition->CriticalGustSeconds);
    bCritical=Critical;
    if (!Knight->Combat->CanAct())
    {
        if (bPending || bFollowUp) Cancel(TEXT("stagger"));
        return;
    }
    if (State->BossPhase==2 && Now>=NextGust) Gust(TEXT("interval"));
    if (Stage==S::Rush) { StepRush(Dt); return; }
    if (Stage==S::Airborne)
    {
        if (Now-Since>.12 && Movement->IsMovingOnGround()) Strike();
        else if (Now-Since>2.5) Cancel(TEXT("landing_timeout"));
        return;
    }
    if (Stage==S::Striking)
    {
        if (!Knight->Blade->bAttacking)
        {
            if (Knight->Blade->bInterrupted) Cancel(TEXT("interrupted"));
            else Recover();
        }
        return;
    }
    if (Stage==S::Windup)
    {
        const double Age=Now-Since;
        if (!bTargetLocked)
        {
            if (Age<Active.TrackUntil) Face(Dt);
            else
            {
                Heading=Knight->GetActorForwardVector().GetSafeNormal2D();
                LockedDistance=Range;
                bTargetLocked=true;
                Record(TEXT("tracking_ended"),TEXT("windup_limit"));
            }
        }
        if (Age<Active.Windup) return;
        Knight->Blade->EndTelegraph();
        if (Current==E::LeapSlam)
        {
            const float Speed=FMath::Clamp((LockedDistance-122.f)/.82f,0.f,630.f);
            Knight->LaunchCharacter(Heading*Speed+FVector(0,0,410),true,true);
            Enter(S::Airborne);
        }
        else if (Current==E::Shoulder || Current==E::Thrust || Current==E::DragRush)
        {
            if (!Knight->Blade->BeginRush(Current,Heading)) { Cancel(TEXT("rush_unavailable")); return; }
            Knight->Blade->bParryable=Active.bParryable;
            Enter(S::Rush);
            Record(TEXT("pattern_committed"),TEXT("sweep"));
        }
        else Strike();
        return;
    }
    if (Now<ReadyAt || Knight->Blade->bAttacking || !Movement->IsMovingOnGround()) return;
    Face(Dt);
    const float Angle=FMath::Abs(FMath::FindDeltaAngleDegrees(Knight->GetActorRotation().Yaw,Offset.Rotation().Yaw));
    // Frames spent waiting for stamina must not advance the seeded sequence.
    FRandomStream Candidate=Stream;
    const int32 Pick=Definition->PatternSet->Choose(Candidate,State->BossPhase,Range,Angle,Previous);
    if (Pick==INDEX_NONE)
    {
        if (Range>155 && Angle<50)
        {
            Movement->MaxWalkSpeed=Definition->PursuitSpeed;
            Knight->AddMovementInput(Offset.GetSafeNormal2D(),1,true);
        }
        Stage=S::Pursuit;
        bFollowUp=false;
        return;
    }
    if (Knight->Attributes->GetStamina()<RTPSStrike::Get(Definition->PatternSet->Patterns[Pick].Strike).Cost) return;
    Stream=Candidate;
    if (bFollowUp) ++ChainCount;
    Start(Pick,bFollowUp ? TEXT("follow_up") : TEXT("weighted"));
}
