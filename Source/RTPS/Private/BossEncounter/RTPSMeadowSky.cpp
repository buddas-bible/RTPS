#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatAttributes.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "Components/AudioComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/RTPSRuntimeTest.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Sound/SoundWave.h"

void URTPSMeadowDirector::SetupSky()
{
    auto* W=GetWorld();
    for (auto* A:TActorRange<ADirectionalLight>(W))
    {
        if (A->ActorHasTag(TEXT("MeadowSun"))) Sun=A->FindComponentByClass<UDirectionalLightComponent>();
        if (A->ActorHasTag(TEXT("MeadowMoon"))) Moon=A->FindComponentByClass<UDirectionalLightComponent>();
    }
    for (auto* A:TActorRange<ASkyLight>(W)) Sky=A->GetLightComponent();
    for (auto* A:TActorRange<AExponentialHeightFog>(W)) Fog=A->GetComponent();
    for (auto* A:TActorRange<APostProcessVolume>(W)) Volume=A;
    Wind=LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/Materials/MPC_Wind.MPC_Wind"));
    MeadowLighting=LoadObject<UMaterialParameterCollection>(nullptr,
        TEXT("/Game/Materials/MPC_MeadowLighting.MPC_MeadowLighting"));
    auto Bed=[&](const TCHAR* Path)
    {
        auto* Sound=LoadObject<USoundWave>(nullptr,Path);
        return Sound ? UGameplayStatics::SpawnSound2D(W,Sound,.001f,1,0,nullptr,false,true) : nullptr;
    };
    DayBed=Bed(TEXT("/Game/BossEncounter/Direction/S_MeadowDay.S_MeadowDay"));
    NightBed=Bed(TEXT("/Game/BossEncounter/Direction/S_MeadowNight.S_MeadowNight"));
    if (!Sun || !Moon || !Sky || !Fog || !Volume || !Wind || !MeadowLighting)
    {
        UE_LOG(LogTemp,Error,TEXT("Meadow lighting rig is incomplete"));
        return;
    }
    MorningSun=Sun->Intensity;
    MorningYaw=Sun->GetComponentRotation().Yaw;
    MorningSky=Sky->Intensity;
    MorningFog=Fog->FogDensity;
    MorningEV=Volume->Settings.AutoExposureBias;
    const auto Initial=W->GetSubsystem<URTPSVegetationGridSubsystem>()->GetFireWind();
    MorningWind=Initial.Size2D();
    WindYaw=Initial.Rotation().Yaw;
    SetupPalette();
    bReady=true;
    Light(0);
}

void URTPSMeadowDirector::Light(float Progress,float Gust)
{
    Display=FMath::Clamp(Progress,0.f,1.f);
    WindScale=Gust;
    if (!bReady) return;
    // Hermite segments with zero slope at the B01 lighting studies and solar noon.
    struct FKeyframe
    {
        float P,Pitch,Yaw,Lux,Kelvin,Lunar,Altitude,SkyPower,Density,EV,Heading,Speed;
    };
    const FKeyframe Keys[]={
        {0,-15,MorningYaw,MorningSun,4400,0,4,MorningSky,MorningFog,MorningEV,0,MorningWind},
        {.15f,-63,55,16,5900,0,4,1.2f,.012f,.06f,12,.82f},
        {.30f,-32,98,9,4900,0,4,.95f,.019f,-.08f,26,1},
        {.45f,-4,135,3,3000,0,4,.72f,.028f,-.20f,40,1.2f},
        {.50f,20,155,0,3000,.45f,29,.28f,.019f,-.62f,60,1.5f},
        {1,44,185,0,3000,.32f,62,.22f,.023f,-.82f,99,1.95f}
    };
    int32 I=1;
    while (I<UE_ARRAY_COUNT(Keys)-1 && Display>Keys[I].P) ++I;
    const auto& A=Keys[I-1];
    const auto& B=Keys[I];
    const float T=FMath::SmoothStep(A.P,B.P,Display);
    auto V=[&](float FKeyframe::*Member){return FMath::Lerp(A.*Member,B.*Member,T);};
    // Hand off direct light at the horizon. Even a nearly dark directional
    // light schedules a full set of shadow cascades over the meadow.
    // Sky lighting, exposure and the cel ramp keep blending through twilight.
    constexpr float HorizonFadeDegrees=4.f;
    const float SunPitch=V(&FKeyframe::Pitch);
    const float SunWeight=FMath::SmoothStep(0.f,HorizonFadeDegrees,-SunPitch);
    const float MoonWeight=FMath::SmoothStep(0.f,HorizonFadeDegrees,SunPitch);
    Sun->SetWorldRotation(FRotator(SunPitch,V(&FKeyframe::Yaw),0));
    Sun->SetIntensity(V(&FKeyframe::Lux)*SunWeight);
    Sun->SetTemperature(V(&FKeyframe::Kelvin));
    Moon->SetWorldRotation(FRotator(-V(&FKeyframe::Altitude),V(&FKeyframe::Yaw)-180,0));
    Moon->SetIntensity(V(&FKeyframe::Lunar)*MoonWeight);
    Sky->SetIntensity(V(&FKeyframe::SkyPower));
    Fog->SetFogDensity(V(&FKeyframe::Density));
    Volume->Settings.bOverride_AutoExposureBias=true;
    Volume->Settings.AutoExposureBias=V(&FKeyframe::EV);
    UpdatePalette();
    const FVector Dir=FRotator(0,WindYaw+V(&FKeyframe::Heading),0).Vector();
    const float Speed=V(&FKeyframe::Speed)*Gust;
    // NPC_Wind mirrors the MPC. Fire simulation and the HUD read this same collection.
    UKismetMaterialLibrary::SetVectorParameterValue(this,Wind,TEXT("WindDirection"),FLinearColor(Dir.X,Dir.Y,0,1));
    UKismetMaterialLibrary::SetScalarParameterValue(this,Wind,TEXT("WindStrength"),Speed);
    const float Night=FMath::SmoothStep(.36f,.5f,Display);
    DayGain=(1-Night)*Gust*.57f;
    NightGain=Night*Gust*.48f;
    // Keep the inaudible loop alive on platforms that cull zero-volume voices.
    if (IsValid(DayBed)) DayBed->SetVolumeMultiplier(FMath::Max(.0001f,DayGain));
    if (IsValid(NightBed)) NightBed->SetVolumeMultiplier(FMath::Max(.0001f,NightGain));
}

void URTPSMeadowDirector::Sample(const TCHAR* Label) const
{
    if (RTPSRuntimeTest::Directory().IsEmpty() || !bReady) return;
    const auto Velocity=GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>()->GetFireWind();
    RTPSRuntimeTest::Emit(TEXT("environment_sample"),{
        {TEXT("attempt_id"),State->AttemptId.ToString()},{TEXT("step"),Label},
        {TEXT("hp"),LexToString(Knight->Attributes->GetHealth())},
        {TEXT("max_hp"),LexToString(Knight->Attributes->GetMaxHealth())},
        {TEXT("minimum_ratio"),LexToString(1-Target)},{TEXT("target"),LexToString(Target)},
        {TEXT("display"),LexToString(Display)},{TEXT("sun"),LexToString(Sun->Intensity)},
        {TEXT("pitch"),LexToString(Sun->GetComponentRotation().Pitch)},
        {TEXT("moon"),LexToString(Moon->Intensity)},{TEXT("sky"),LexToString(Sky->Intensity)},
        {TEXT("fog"),LexToString(Fog->FogDensity)},{TEXT("exposure"),LexToString(Volume->Settings.AutoExposureBias)},
        {TEXT("wind"),Velocity.ToString()},{TEXT("wind_strength"),LexToString(Velocity.Size2D())},
        {TEXT("day_gain"),LexToString(DayGain)},{TEXT("night_gain"),LexToString(NightGain)},
        {TEXT("flaming"),LexToString(Knight->Blade->IsFlaming())},
        {TEXT("input"),PC->IsMoveInputIgnored() ? TEXT("cinematic") : TEXT("game")},
        {TEXT("scene_time"),LexToString(Time)},{TEXT("world_time"),LexToString(GetWorld()->GetTimeSeconds())}});
}
