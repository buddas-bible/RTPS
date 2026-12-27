#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBladeEmbers.h"
#include "Materials/MaterialInterface.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "BossEncounter/RTPSMeadowBendComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Components/CapsuleComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Grass/RTPSGrassCut.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "LevelSequencePlayer.h"
#include "Misc/CommandLine.h"

// Drive actual GAS, input, camera and OpenLevel. This observer must tick during a paused sequence.
struct FRTPSDirectionProbe
{
    using Shot=EMeadowScene;
    int32 Attempt=0, Step=0, Frames=0, Protected=0;
    float Last=-1, Duration=0, MaxTravel=0, VictoryTravel=0;
    double WaitUntil=0;
    bool Done=false, Blocked=false, SawMeet=false, SawVictory=false, Silent=false;
    FVector CameraStart, Site=FVector(-350,50,0), Dry=FVector(-350,550,0), Cut=FVector(350,50,0);
    int32 CutCount=0;
    float Pressure=0;
    TArray<FString> Checks;

    void Finish(URTPSMeadowDirector& D,const TCHAR* Failure=nullptr)
    {
        Done=true;
        if (Failure)
        {
            D.Sample(Failure);
            RTPSRuntimeTest::Emit(TEXT("direction_debug"),{
                {TEXT("view"),D.PC->PlayerCameraManager->GetCameraLocation().ToString()},
                {TEXT("shot"),D.Camera ? D.Camera->GetActorLocation().ToString() : TEXT("")},
                {TEXT("knight"),D.Knight->GetActorLocation().ToString()},
                {TEXT("retreat"),D.Retreat.ToString()},{TEXT("start"),D.StartPose.GetLocation().ToString()},
                {TEXT("time"),LexToString(D.Time)},{TEXT("world_time"),LexToString(D.GetWorld()->GetTimeSeconds())}});
        }
        RTPSRuntimeTest::Emit(TEXT("direction_result"),{
            {TEXT("attempt_id"),D.State->AttemptId.ToString()},{TEXT("case"),LexToString(Attempt)},
            {TEXT("result"),Failure ? TEXT("FAIL") : TEXT("PASS")},{TEXT("failedStep"),Failure ? Failure : TEXT("")},
            {TEXT("step"),LexToString(Step)},{TEXT("checks"),FString::Join(Checks,TEXT(","))},
            {TEXT("map"),D.GetWorld()->GetMapName()},{TEXT("meetings"),LexToString(D.Meetings)},
            {TEXT("changes"),LexToString(D.State->PhaseChanges)},{TEXT("victories"),LexToString(D.Victories)},
            {TEXT("bend_pressure"),LexToString(Pressure)},
            {TEXT("activations"),LexToString(D.Knight->Blade->Activations)},
            {TEXT("duration"),LexToString(Duration)},{TEXT("protected_frames"),LexToString(Protected)},
            {TEXT("requests"),LexToString(D.Requests)},{TEXT("lit"),LexToString(D.Lit)},
            {TEXT("contact"),D.Contact.ToString()},{TEXT("camera_travel"),LexToString(MaxTravel)},
            {TEXT("pullback"),LexToString(VictoryTravel)},{TEXT("cut_roots"),LexToString(CutCount)}});
        if (Failure || Attempt==9) return;
        if (Attempt==8) UGameplayStatics::OpenLevel(&D,TEXT("/Game/BossEncounter/Maps/L_BossMeadow"));
        else D.GetWorld()->GetAuthGameMode<ARTPSBossGameMode>()->Retry();
    }

    void Tick(URTPSMeadowDirector& D)
    {
        if (Done) return;
        auto* W=D.GetWorld();
        auto& S=*D.State;
        auto* K=D.Knight.Get();
        auto* H=D.Player.Get();
        auto* PC=D.PC.Get();
        auto* Grid=W->GetSubsystem<URTPSVegetationGridSubsystem>();
        auto HP=[&](){return K->Attributes->GetHealth()*100/K->Attributes->GetMaxHealth();};
        auto Health=[&](float Percent)
        {
            const float Delta=(HP()-Percent)*K->Attributes->GetMaxHealth()*.01f;
            return Delta>0 ? K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,Delta,0) : K->Combat->Restore(-Delta,0);
        };
        auto Tap=[&](FKey Key)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1.f));
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0.f));
        };
        auto Place=[&](ARTPSCombatCharacter* Actor,FVector P,float Yaw)
        {
            FHitResult Hit;
            if (!W->LineTraceSingleByObjectType(Hit,FVector(P.X,P.Y,4000),FVector(P.X,P.Y,-2000),
                FCollisionObjectQueryParams(ECC_WorldStatic))) return false;
            Actor->GetCharacterMovement()->StopMovementImmediately();
            Actor->ConsumeMovementInputVector();
            Actor->SetActorLocationAndRotation(Hit.ImpactPoint+FVector(0,0,Actor->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2),
                FRotator(0,Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
            Actor->GetCharacterMovement()->bForceNextFloorCheck=true;
            return true;
        };
        auto Control=[&](){return !S.bTransitioning && !W->IsPaused() && !PC->IsMoveInputIgnored() &&
            !PC->IsLookInputIgnored() && PC->MeadowHUD->IsVisible() && PC->GetViewTarget()==H;};
        const double Now=W->GetTimeSeconds();
#define VERIFY_B13(Name,Expr) do { if (!(Expr)) return Finish(D,TEXT(Name)); Checks.AddUnique(TEXT(Name)); } while(false)
        if (++Frames>2400) return Finish(D,TEXT("timeout"));
        VERIFY_B13("monotonic",D.Display+.0001f>=Last);
        Last=D.Display;
        if (D.Scene!=Shot::None)
        {
            VERIFY_B13("sequence_camera",D.Playback && D.Camera && PC->GetViewTarget()==D.Camera && D.bPausedByScene);
            VERIFY_B13("paused",W->IsPaused() && FMath::Abs(Now-D.FrozenAt)<.001 && S.bTransitioning &&
                PC->IsMoveInputIgnored() && PC->IsLookInputIgnored() && !PC->MeadowHUD->IsVisible());
            if (D.Time<.04f) CameraStart=D.Camera->GetActorLocation();
            const float Travel=FVector::Distance(CameraStart,D.Camera->GetActorLocation());
            MaxTravel=FMath::Max(MaxTravel,Travel);
            if (D.Time>.55f)
            {
                VERIFY_B13("view_tracks_sequence",Travel>2 && PC->PlayerCameraManager->GetCameraLocation().Equals(
                    D.Camera->GetActorLocation(),45) && FVector::Dist(D.Camera->GetActorLocation(),K->GetActorLocation())<2400);
            }
            if (D.Scene==Shot::Meet)
            {
                SawMeet=true;
                if (Attempt>1 && D.Time>.17f) Tap(EKeys::Enter);
            }
            if (D.Scene==Shot::Ignition)
            {
                ++Protected;
                Duration=D.Time;
                if (!Blocked)
                {
                    const auto Count=PC->Actions.Requests;
                    Tap(EKeys::One);
                    Tap(EKeys::I);
                    VERIFY_B13("blocked_input",PC->Actions.Requests==Count && !PC->MeadowHUD->IsClickMode() &&
                        !H->Blade->bAttacking && !K->Blade->bAttacking && PC->Actions.Check(*PC,EMeadowAction::Light)==EMeadowReject::Busy);
                    VERIFY_B13("blocked_damage",!K->Combat->ApplyHit(H,ERTPSDamageKind::Weapon,10,0) &&
                        !H->Combat->ApplyHit(K,ERTPSDamageKind::Weapon,10,0));
                    Blocked=true;
                }
                if (D.Time>1.7f && Pressure==0)
                {
                    const FVector P=K->GetActorLocation()+FVector(105,0,0);
                    Pressure=UKismetRenderingLibrary::ReadRenderTargetRawUV(W,H->GrassBend->Field,
                        .5+P.X/16384,.5+P.Y/16384,false).B;
                    VERIFY_B13("gust_mask",Pressure>0 && Grid->GetFireWind().Size2D()>2);
                    D.Sample(TEXT("gust_peak"));
                }
                if (D.Time>3.55f && D.Time<4.05f && !Silent)
                {
                    VERIFY_B13("stillness",D.bGust && D.DayGain<.001f && D.NightGain<.001f && Grid->GetFireWind().IsNearlyZero(.001));
                    Silent=true;
                    D.Sample(TEXT("stillness"));
                }
                if (Attempt==8 && D.Time>.7f) return Finish(D);
                if ((Attempt==2 && D.Time>.20f) || (Attempt==3 && D.Time>4.05f) || (Attempt==4 && D.Time>4.29f))
                {
                    VERIFY_B13("skip_side",K->Blade->IsFlaming()==(Attempt==4));
                    Tap(EKeys::Enter);
                }
            }
            if (D.Scene==Shot::Victory)
            {
                SawVictory=true;
                VictoryTravel=FMath::Max(VictoryTravel,Travel);
                if (Attempt==7)
                {
                    VERIFY_B13("preserve_marks",Grid->IsBurnt(Site) && Grid->IsBurnt(Dry) &&
                        Grid->GetCellAtLocation(Cut).StumpCount==CutCount && CutCount>0);
                }
                else if (D.Time>.8f) Tap(EKeys::Enter);
            }
            return;
        }
        if (Step==0)
        {
            if (Frames<12) return;
            VERIFY_B13("morning_reset",D.bReady && !D.Meetings && !D.Victories && !D.Transitions && D.Display==0 &&
                S.BossPhase==1 && !S.PhaseChanges && !K->Blade->IsFlaming() && Control() && D.Moon->Intensity==0 &&
                FMath::IsNearlyEqual(D.Sun->GetComponentRotation().Pitch,-15.,.1) && HP()==100 &&
                W->WorldType==EWorldType::PIE && PC->GetNetMode()==NM_Standalone);
            VERIFY_B13("day_audio",IsValid(D.DayBed) && D.DayBed->IsPlaying() && D.DayBed->VolumeMultiplier>.1f);
            if (Attempt==9)
            {
                if (Frames<100) return;
                return Finish(D);
            }
            if (Attempt==7)
            {
                VERIFY_B13("prepare_fire",Grid->TryIgniteCell(Site) && Grid->TryIgniteCell(Dry));
                Step=70;
                return;
            }
            VERIFY_B13("approach",Place(H,K->GetActorLocation()+FVector(595,0,0),180));
            Step=1;
            return;
        }
        if (Step==70)
        {
            if (!Grid->IsBurnt(Site) || !Grid->IsBurnt(Dry)) return;
            const auto* Normal=Grid->FindFireState(Grid->CellCoordinates(Site));
            VERIFY_B13("scorch_and_loss",Normal && Normal->ScorchAmount>0 && Grid->GetCellAtLocation(Site).InstanceCount>0 &&
                Grid->GetCellAtLocation(Dry).Fuel==0);
            TArray<FRTPSGrassCutPiece> Pieces;
            Cut.Z=Grid->GetGrassMapSample(Cut).GroundZ;
            const FRTPSBladePath Sweep[]={{Cut,Cut+FVector(0,0,65),74}};
            RTPSGrassCut::Capture(*H,nullptr,Pieces,Cut,74,Sweep);
            CutCount=Grid->GetCellAtLocation(Cut).StumpCount;
            VERIFY_B13("cut_then_lethal",CutCount && Health(0));
            Step=71;
            return;
        }
        if (Step==71)
        {
            if (!SawVictory) return;
            VERIFY_B13("direct_death",D.Victories==1 && !D.Transitions && !D.Requests && !S.PhaseChanges &&
                S.Result==ERTPSDuelResult::Victory && VictoryTravel>900 && Control());
            return Finish(D);
        }
        if (Step==1)
        {
            if (!SawMeet) return;
            VERIFY_B13("meet_once",D.Meetings==1 && S.bInCombat && Control());
            VERIFY_B13("leave_radius",Place(H,K->GetActorLocation()+FVector(1700,0,0),180));
            Step=2;
            return;
        }
        if (Step==2)
        {
            VERIFY_B13("reenter",Place(H,K->GetActorLocation()+FVector(640,0,0),180));
            Step=3;
            return;
        }
        if (Step==3)
        {
            VERIFY_B13("no_repeat",D.Meetings==1 && Place(H,K->GetActorLocation()+FVector(2250,0,0),180));
            VERIFY_B13("gas_damage",Health(Attempt==1 ? 85 : 80));
            Step=4;
            return;
        }
        if (Step>=4 && Step<=6)
        {
            const int Percent=Attempt==1 ? 85-15*(Step-4) : 80;
            if (!FMath::IsNearlyEqual(D.Display,1-Percent*.01f,.0001f)) return;
            D.Sample(*FString::Printf(TEXT("hp_%d"),Percent));
            if (Attempt==1 && Step<6)
            {
                VERIFY_B13("next_band",Health(Percent-15));
                ++Step;
                return;
            }
            const FVector Where=Attempt==6 ? FVector(50,-6750,0) : FVector(-350,50,0);
            VERIFY_B13("position",Place(K,Where,0) && Place(H,Where+FVector(1400,0,0),180));
            VERIFY_B13("threshold",Health(Attempt==1 ? 50 : 25));
            Step=7;
            return;
        }
        if (Step==7)
        {
            if (S.BossPhase!=2) return;
            VERIFY_B13("timing",Blocked && D.Meetings==1 && D.Transitions==1 && S.PhaseChanges==1 && D.bSunset &&
                (D.bSkip || (Silent && Duration>=5 && Duration<=8)));
            Duration=D.Time;
            VERIFY_B13("night_audio",IsValid(D.NightBed) && D.NightBed->IsPlaying() && D.NightBed->VolumeMultiplier>.1f);
            VERIFY_B13("one_activation",K->Blade->Activations==1 && K->Blade->Embers && K->Blade->EmberMaterial);
            VERIFY_B13("retreat",FVector::Dist2D(D.StartPose.GetLocation(),K->GetActorLocation())>120);
            VERIFY_B13("night",Control() && D.Sun->Intensity==0 && D.Moon->Intensity>0 &&
                K->Blade->IsFlaming() && K->GetMesh()->GetOverlayMaterial() && D.bGust && K->Patterns->GustCount==1);
            VERIFY_B13("contact",D.Requests==1 && D.Lit==(Attempt==6 ? 0 : 1));
            VERIFY_B13("preserved_damage",FMath::IsNearlyEqual(HP(),Attempt==1 ? 50.f : 25.f,.01f));
            Tap(EKeys::One);
            VERIFY_B13("control_restored",H->Blade->bAttacking);
            // Leave the newly ignited cell before measuring exact HP bands.
            // B11 fire damage stays enabled, including on the knight.
            VERIFY_B13("clear_fire",Place(K,FVector(-1150,750,0),0) && Place(H,FVector(950,750,0),180));
            if (Attempt==1) VERIFY_B13("hp40",Health(40));
            else VERIFY_B13("healed60",Health(60));
            WaitUntil=Now+.45;
            Step=8;
            return;
        }
        if (Step==8)
        {
            if (Now<WaitUntil) return;
            VERIFY_B13("no_rewind",D.Display>=(Attempt==1 ? .599f : .749f) && S.PhaseChanges==1 && D.Moon->Intensity>0);
            D.Sample(Attempt==1 ? TEXT("hp_40") : TEXT("heal_60"));
            VERIFY_B13("deep_damage",Health(Attempt==1 ? 20 : 15));
            Step=9;
            return;
        }
        if (Step==9)
        {
            if (D.Display<(Attempt==1 ? .799f : .849f)) return;
            VERIFY_B13("exact_hp",FMath::IsNearlyEqual(HP(),Attempt==1 ? 20.f : 15.f,.01f));
            D.Sample(Attempt==1 ? TEXT("hp_20") : TEXT("hp_15"));
            VERIFY_B13("once_only",S.PhaseChanges==1 && D.Requests==1 && D.Moon->Intensity>0);
            if (Attempt==1) VERIFY_B13("kill",Health(0));
            else VERIFY_B13("loss",H->Combat->ApplyHit(K,ERTPSDamageKind::Weapon,1000,0));
            Step=10;
            return;
        }
        if (Step==10 && S.Result!=ERTPSDuelResult::Fighting)
        {
            VERIFY_B13("result",Attempt==1 ? SawVictory && D.Victories==1 : !D.Victories && S.Result==ERTPSDuelResult::Defeat);
            Finish(D);
        }
#undef VERIFY_B13
    }
};

void URTPSMeadowDirector::StartProbe()
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !FParse::Param(FCommandLine::Get(),TEXT("RTPSDirectionTest"))) return;
    static int32 Attempt=0;
    Probe=MakeShared<FRTPSDirectionProbe>();
    Probe->Attempt=++Attempt;
}

void URTPSMeadowDirector::VerifyFrame()
{
    Probe->Tick(*this);
}
#endif
