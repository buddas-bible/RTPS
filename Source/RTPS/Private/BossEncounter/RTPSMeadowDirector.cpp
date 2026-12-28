#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBladeEmbers.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DefaultLevelSequenceInstanceData.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/App.h"
#include "MovieScene.h"
#include "Sound/SoundBase.h"

URTPSMeadowDirector::URTPSMeadowDirector()
{
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.bTickEvenWhenPaused=true;
    PrimaryComponentTick.TickGroup=TG_PostUpdateWork;
}

void URTPSMeadowDirector::Initialize(ARTPSBossPlayerController& Controller,ARTPSHero& Hero,ARTPSBossGameState& Game)
{
    PC=&Controller;
    Player=&Hero;
    State=&Game;
    Knight=Game.AshKnight;
    SetupSky();
    for (const TCHAR* Name : {TEXT("Meet"),TEXT("Ignition"),TEXT("Victory")})
    {
        const FString Path=FString::Printf(TEXT("/Game/BossEncounter/Direction/LS_Meadow%s.LS_Meadow%s"),Name,Name);
        Shots.Add(LoadObject<ULevelSequence>(nullptr,*Path));
    }
    Sample(TEXT("morning"));
#if UE_BUILD_DEVELOPMENT
    StartProbe();
    StartVisualProbe();
#endif
}

bool URTPSMeadowDirector::Meet()
{
    if (Meetings || !State) return false;
    ++Meetings;
    BeginScene(EMeadowScene::Meet);
    return true;
}

void URTPSMeadowDirector::Ignite()
{
    if (Transitions || !State) return;
    ++Transitions;
    BeginScene(EMeadowScene::Ignition);
}

void URTPSMeadowDirector::Victory()
{
    if (Victories || !State) return;
    ++Victories;
    if (FireLight) FireLight->SetVisibility(false);
    BeginScene(EMeadowScene::Victory);
}

void URTPSMeadowDirector::BeginScene(EMeadowScene Kind)
{
    Scene=Kind;
    State->bTransitioning=true;
    Time=0;
    From=Display;
    Target=1-Knight->Patterns->MinimumHealth();
    bSkip=false;
    Player->InterruptActions();
    if (PC->MeadowHUD && PC->MeadowHUD->IsClickMode()) PC->MeadowHUD->SetClickMode(false);
    PC->FlushPressedKeys();
    PC->SetIgnoreMoveInput(true);
    PC->SetIgnoreLookInput(true);
    bHUD=PC->MeadowHUD && PC->MeadowHUD->IsVisible();
    if (bHUD) PC->MeadowHUD->SetVisibility(ESlateVisibility::Collapsed);
    PreviousView=PC->GetViewTarget();
    bMoveCamera=GetWorld()->bIsCameraMoveableWhenPaused;
    GetWorld()->bIsCameraMoveableWhenPaused=true;
    FrozenAt=GetWorld()->GetTimeSeconds();
    bPausedByScene=UGameplayStatics::SetGamePaused(this,true);
    Player->GrassBend->SetTickableWhenPaused(true);
    if (Kind!=EMeadowScene::Victory)
    {
        const FVector Facing=(Player->GetActorLocation()-Knight->GetActorLocation()).GetSafeNormal2D();
        if (!Facing.IsNearlyZero()) Knight->SetActorRotation(Facing.Rotation());
    }
    StartPose=Knight->GetActorTransform();
    Grip=Knight->Blade->GetRelativeTransform();
    Body=Knight->GetMesh()->GetRelativeTransform();
    Retreat=StartPose.GetLocation();
    if (Kind==EMeadowScene::Ignition)
    {
        // Resolve the target once so a skipped shot travels the same distance.
        RetreatPath.Add(Retreat);
        const auto Capsule=Knight->GetCapsuleComponent()->GetCollisionShape();
        FCollisionQueryParams Params(SCENE_QUERY_STAT(MeadowRetreat),false,Knight);
        // A line trace ignores the capsule radius on slopes. Sweep down at short
        // intervals, keeping the capsule above walkable ground even on a ridge.
        const FVector Up(0,0,55);
        for (int32 I=0; I<5; ++I)
        {
            const FVector Back=Retreat-Knight->GetActorForwardVector()*37;
            FHitResult Floor,Wall;
            if (!GetWorld()->SweepSingleByChannel(Floor,Back+Up,Back-Up,FQuat::Identity,ECC_Pawn,Capsule,Params) ||
                !Knight->GetCharacterMovement()->IsWalkable(Floor)) break;
            const FVector Goal=Floor.Location+FVector(0,0,2);
            if (GetWorld()->SweepSingleByChannel(Wall,Retreat,Goal,FQuat::Identity,ECC_Pawn,
                Knight->GetCapsuleComponent()->GetCollisionShape(-4.f),Params) &&
                !Knight->GetCharacterMovement()->IsWalkable(Wall)) break;
            Retreat=Goal;
            RetreatPath.Add(Goal);
        }
    }
    if (Kind==EMeadowScene::Meet) Knight->Blade->Telegraph(ERTPSStrike::Smash,2.9f);
    if (Kind==EMeadowScene::Ignition) Knight->Blade->Telegraph(ERTPSStrike::Cleave,3.8f);

    auto* Sequence=Shots[int32(Kind)-1].Get();
    const auto* Movie=Sequence ? Sequence->GetMovieScene() : nullptr;
    Duration=Kind==EMeadowScene::Meet ? 2.9f : Kind==EMeadowScene::Ignition ? 6.5f : 4.2f;
    if (Movie && Movie->GetPossessableCount()==1)
    {
        Camera=GetWorld()->SpawnActor<ACameraActor>();
        ALevelSequenceActor* Spawned=nullptr;
        FMovieSceneSequencePlaybackSettings Options;
        Options.bDisableCameraCuts=true;
        Playback=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Sequence,Options,Spawned);
        SequenceActor=Spawned;
        if (Camera && Playback && Spawned)
        {
            Duration=Playback->GetDuration().AsSeconds();
            Camera->GetCameraComponent()->SetFieldOfView(56.f);
            Spawned->bOverrideInstanceData=true;
            auto* Origin=CastChecked<UDefaultLevelSequenceInstanceData>(Spawned->DefaultInstanceData);
            Origin->TransformOrigin=FTransform(StartPose.GetRotation(),Knight->GetCharacterMovement()->GetActorFeetLocation());
            Spawned->SetBinding(UE::MovieScene::FRelativeObjectBindingID(Sequence->GetMovieScene()->GetPossessable(0).GetGuid()),{Camera.Get()});
            Evaluate(0);
            PC->SetViewTarget(Camera);
            return;
        }
    }
    UE_LOG(LogTemp,Error,TEXT("Missing Meadow shot %d"),int32(Kind));
    Complete();
}

void URTPSMeadowDirector::Skip()
{
    if (Scene!=EMeadowScene::None) bSkip=true;
}

void URTPSMeadowDirector::TouchGround()
{
    if (bContact) return;
    bContact=true;
    auto* Blade=Knight->Blade.Get();
    const FVector Tip=Blade->GetComponentTransform().TransformPosition(FVector(Blade->Length,0,0));
    if (!Blade->GroundAt(Tip,Contact) || FMath::Abs(Contact.Z-Tip.Z)>10) return;
    ++Requests;
    Lit+=GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>()->TryIgniteCell(Contact);
    if (Blade->Embers) Blade->Embers->Spark(Contact,Knight->GetActorForwardVector());
    Sample(TEXT("first_contact"));
}

void URTPSMeadowDirector::Evaluate(float Seconds)
{
    // Scrub real camera tracks on a clock independent of the paused game world.
    if (Playback) Playback->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(
        FMath::Min(Seconds,Duration-.001f),EUpdatePositionMethod::Jump));
    auto* Blade=Knight->Blade.Get();
    auto* Mesh=Knight->GetMesh();
    if (Scene==EMeadowScene::Victory)
    {
        const float Fall=FMath::SmoothStep(.1f,1.85f,Seconds);
        Mesh->SetRelativeRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(86.f*Fall))*Body.GetRotation());
        Mesh->SetRelativeLocation(Body.GetLocation()+FVector(0,0,12*Fall));
        Light(FMath::Lerp(From,Target,FMath::SmoothStep(0.f,Duration,Seconds)));
        return;
    }
    // Sample only the wind-up of the real weapon montage. No attack notifies or hit windows.
    if (Blade->Tell && Mesh->GetAnimInstance())
    {
        const float Pose=Scene==EMeadowScene::Meet ? FMath::SmoothStep(.3f,2.55f,Seconds) :
            FMath::SmoothStep(1.f,3.8f,Seconds)*(1-FMath::SmoothStep(4.25f,5.4f,Seconds));
        Mesh->GetAnimInstance()->Montage_SetPosition(Blade->Tell,Pose*.29f);
        Mesh->TickAnimation(.016f,false);
        Mesh->RefreshBoneTransforms();
    }
    if (Scene==EMeadowScene::Meet) return;
    const float Distance=FMath::SmoothStep(0.f,1.2f,Seconds)*(RetreatPath.Num()-1);
    const int32 Index=FMath::FloorToInt(Distance);
    Knight->SetActorLocation(FMath::Lerp(RetreatPath[Index],RetreatPath[FMath::Min(Index+1,RetreatPath.Num()-1)],Distance-Index),
        false,nullptr,ETeleportType::TeleportPhysics);
    if (Seconds>=1.15f && !bGust)
    {
        bGust=true;
        Knight->Patterns->Gust(TEXT("transition"));
    }
    const float Sunset=FMath::Max(From,.45f);
    const float P=Seconds<2.6f ? FMath::Lerp(From,Sunset,FMath::SmoothStep(0.f,2.6f,Seconds)) :
        FMath::Lerp(Sunset,Target,FMath::SmoothStep(2.9f,6.35f,Seconds));
    const float Pulse=1+1.6f*FMath::SmoothStep(.85f,1.6f,Seconds)-2.6f*FMath::SmoothStep(2.1f,3.42f,Seconds)
        +FMath::SmoothStep(4.15f,5.8f,Seconds);
    Light(P,FMath::Max(0.f,Pulse));
    if (!bSunset && Seconds>=2.6f)
    {
        bSunset=true;
        Sample(TEXT("sunset_crossing"));
    }
    if (Seconds>=4.15f && !Blade->IsFlaming())
    {
        Blade->SetFlaming(true);
        FireLight=NewObject<UPointLightComponent>(Knight);
        FireLight->SetupAttachment(Blade);
        FireLight->SetRelativeLocation(FVector(90,0,0));
        FireLight->SetLightColor(FLinearColor(1,.19f,.035f));
        FireLight->SetCastShadows(false);
        FireLight->SetAttenuationRadius(405.f);
        FireLight->SetIntensity(2750.f);
        FireLight->RegisterComponent();
        if (Blade->DrawSound) UGameplayStatics::PlaySound2D(this,Blade->DrawSound,.85f,.62f);
        Sample(TEXT("sword_ignited"));
    }
    if (Seconds>=4.15f)
    {
        const auto Lower=Blade->DragRotation(-Knight->GetActorForwardVector(),0).Quaternion();
        const FQuat Palm=Mesh->GetSocketQuaternion(TEXT("hand_r"))*Grip.GetRotation();
        Blade->SetWorldRotation(FQuat::Slerp(Palm,Lower,FMath::SmoothStep(4.15f,5.55f,Seconds)));
        if (Seconds>=5.55f) TouchGround();
    }
}

void URTPSMeadowDirector::Release()
{
    if (Playback) Playback->Stop();
    if (IsValid(PC))
    {
        PC->SetViewTarget(PreviousView.IsValid() ? PreviousView.Get() : Player.Get());
        PC->PlayerCameraManager->UpdateCamera(0.f);
        PC->SetIgnoreMoveInput(false);
        PC->SetIgnoreLookInput(false);
        PC->FlushPressedKeys();
        if (bHUD && IsValid(PC->MeadowHUD)) PC->MeadowHUD->SetVisibility(ESlateVisibility::HitTestInvisible);
    }
    GetWorld()->bIsCameraMoveableWhenPaused=bMoveCamera;
    if (IsValid(Player)) Player->GrassBend->SetTickableWhenPaused(false);
    if (IsValid(Camera)) Camera->Destroy();
    if (IsValid(SequenceActor)) SequenceActor->Destroy();
    Camera=nullptr;
    SequenceActor=nullptr;
    Playback=nullptr;
    if (bPausedByScene && !GetWorld()->bIsTearingDown) UGameplayStatics::SetGamePaused(this,false);
    bPausedByScene=false;
}

void URTPSMeadowDirector::Complete()
{
    const EMeadowScene Finished=Scene;
    if (Finished==EMeadowScene::None) return;
    if (Finished==EMeadowScene::Ignition && !bSunset) Evaluate(2.6f);
    Evaluate(Duration);
    if (Finished!=EMeadowScene::Victory)
    {
        Knight->Blade->EndTelegraph();
        Knight->Blade->SetRelativeTransform(Grip);
    }
    Release();
    Scene=EMeadowScene::None;
    if (Finished==EMeadowScene::Ignition) Knight->Patterns->FinishTransition();
    else State->bTransitioning=false;
    if (Finished==EMeadowScene::Victory) State->OnDuelEnded.Broadcast(true);
    Sample(Finished==EMeadowScene::Ignition ? TEXT("night_return") :
        Finished==EMeadowScene::Victory ? TEXT("victory_end") : TEXT("meet_end"));
}

void URTPSMeadowDirector::TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Function)
{
    Super::TickComponent(Dt,Type,Function);
    if (!State || !IsValid(Knight) || !IsValid(PC)) return;
    if (Scene!=EMeadowScene::None)
    {
        Time+=FMath::Min(.1f,float(FApp::GetDeltaTime()));
        if (bSkip || Time>=Duration) Complete();
        else
        {
            Evaluate(Time);
            // LevelTick skips the camera manager during pause unless the entire
            // controller ticks. Refresh just the view, never the pawn or combat input.
            PC->PlayerCameraManager->UpdateCamera(0.f);
        }
    }
    else if (State->Result==ERTPSDuelResult::Fighting && Knight->Patterns->Stage!=ERTPSPatternState::Stopped)
    {
        Target=1-Knight->Patterns->MinimumHealth();
        const float Goal=State->BossPhase==1 ? FMath::Min(Target,.45f) : Target;
        if (Goal>Display) Light(FMath::FInterpConstantTo(Display,Goal,Dt,.32f));
    }
    UpdateBladeInk();
#if UE_BUILD_DEVELOPMENT
    if (VisualProbe) VerifyVisuals();
    if (Probe) VerifyFrame();
#endif
}

void URTPSMeadowDirector::EndPlay(const EEndPlayReason::Type Reason)
{
    if (Scene!=EMeadowScene::None)
    {
        RTPSRuntimeTest::Emit(TEXT("scene_aborted"),{{TEXT("attempt_id"),State->AttemptId.ToString()}});
        Release();
        Scene=EMeadowScene::None;
    }
    if (IsValid(DayBed)) DayBed->Stop();
    if (IsValid(NightBed)) NightBed->Stop();
    Super::EndPlay(Reason);
}
