#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RTPSMeadowDirector.generated.h"

enum class EMeadowScene : uint8 { None, Meet, Ignition, Victory };

// One director per attempt. Combat owns the HP minimum and death arbitration.
// Level Sequences animate the camera, never gameplay state.
UCLASS()
class RTPS_API URTPSMeadowDirector : public UActorComponent
{
    GENERATED_BODY()
public:
    URTPSMeadowDirector();
    void Initialize(class ARTPSBossPlayerController& Controller,class ARTPSHero& Hero,class ARTPSBossGameState& Game);
    bool Meet();
    void Ignite();
    void Victory();
    void Skip();
    virtual void TickComponent(float Dt,ELevelTick Type,FActorComponentTickFunction* Function) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UPROPERTY() TObjectPtr<ARTPSBossPlayerController> PC;
    UPROPERTY() TObjectPtr<ARTPSHero> Player;
    UPROPERTY() TObjectPtr<class ARTPSAshKnight> Knight;
    UPROPERTY() TObjectPtr<ARTPSBossGameState> State;
    UPROPERTY() TObjectPtr<class UDirectionalLightComponent> Sun;
    UPROPERTY() TObjectPtr<UDirectionalLightComponent> Moon;
    UPROPERTY() TObjectPtr<class USkyLightComponent> Sky;
    UPROPERTY() TObjectPtr<class UExponentialHeightFogComponent> Fog;
    UPROPERTY() TObjectPtr<class APostProcessVolume> Volume;
    UPROPERTY() TObjectPtr<class UMaterialParameterCollection> Wind;
    UPROPERTY() TObjectPtr<UMaterialParameterCollection> MeadowLighting;
    UPROPERTY() TObjectPtr<class UAudioComponent> DayBed;
    UPROPERTY() TObjectPtr<UAudioComponent> NightBed;
    UPROPERTY() TObjectPtr<class UPointLightComponent> FireLight;
    UPROPERTY() TArray<TObjectPtr<class ULevelSequence>> Shots;
    UPROPERTY() TObjectPtr<class ALevelSequenceActor> SequenceActor;
    UPROPERTY() TObjectPtr<class ULevelSequencePlayer> Playback;
    UPROPERTY() TObjectPtr<class ACameraActor> Camera;
    TWeakObjectPtr<AActor> PreviousView;
    FTransform StartPose, Grip, Body;
    TArray<FVector> RetreatPath;
    FVector Retreat, Contact=FVector::ZeroVector;
    EMeadowScene Scene=EMeadowScene::None;
    int32 Meetings=0, Transitions=0, Victories=0, Requests=0, Lit=0;
    bool bPausedByScene=false, bMoveCamera=false, bHUD=false, bSkip=false, bGust=false;
    bool bSunset=false, bContact=false, bReady=false;
    float Target=0, Display=0, From=0, Time=0, Duration=0, WindScale=1, DayGain=0, NightGain=0;
    double FrozenAt=0;
    float MorningSun=0, MorningSky=0, MorningFog=0, MorningEV=0, MorningYaw=0, MorningWind=0, WindYaw=0;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> MeadowGrade;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> DuelInk;
    void SetupPalette();
    void UpdatePalette();
    void UpdateBladeInk();
    float LastWindup = -1;
    float LastFlaming = -1;
    void SetupSky();
    void Light(float Progress,float Gust=1);
    void BeginScene(EMeadowScene Kind);
    void Evaluate(float Seconds);
    void TouchGround();
    void Complete();
    void Release();
    void Sample(const TCHAR* Label) const;
#if UE_BUILD_DEVELOPMENT
    friend struct FRTPSVisualProbe;
    friend struct FMeadowBenchmark;
    friend struct FMeadowDemoRun;
    TSharedPtr<struct FRTPSVisualProbe> VisualProbe;
    void StartVisualProbe();
    void VerifyVisuals();
    friend struct FRTPSDirectionProbe;
    TSharedPtr<struct FRTPSDirectionProbe> Probe;
    void StartProbe();
    void VerifyFrame();
#endif
};
