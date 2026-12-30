#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"

void URTPSMeadowDirector::SetupPalette()
{
    // Keep the map's existing blend weight and every unrelated blendable.
    auto& Settings=Volume->Settings;
    // Only the fixed B16 benchmark may opt into SH04 or isolate either old pass.
    FString Comparison;
#if UE_BUILD_DEVELOPMENT
    if (FParse::Param(FCommandLine::Get(),TEXT("MeadowBench")))
        FParse::Value(FCommandLine::Get(),TEXT("MeadowPass="),Comparison);
#endif
    const bool GradeOnly=Comparison==TEXT("Grade");
    const bool InkOnly=Comparison==TEXT("Ink");
    const bool Split=GradeOnly || InkOnly || Comparison==TEXT("Split");
    auto* Pass=LoadObject<UMaterialInterface>(nullptr,Split ?
        TEXT("/Game/BossEncounter/Direction/M_PP_DuelInk.M_PP_DuelInk") :
        TEXT("/Game/BossEncounter/Direction/MI_PP_MeadowDuel.MI_PP_MeadowDuel"));
    for (auto& Layer:Settings.WeightedBlendables.Array)
    {
        auto* Base=Cast<UMaterialInterface>(Layer.Object);
        if (!Base || Base->GetPathName()!=TEXT("/Game/Art/Meadow/MI_PP_Meadow.MI_PP_Meadow")) continue;
        if (!Pass) break;
        MeadowGrade=UMaterialInstanceDynamic::Create(Split ? Base : Pass,this);
        Layer.Object=MeadowGrade;
        if (InkOnly) Layer.Weight=0.f;
        break;
    }
    if (!MeadowGrade || !Pass)
    {
        UE_LOG(LogTemp,Error,TEXT("[BossMeadow] Missing cel lighting pass"));
        return;
    }
    // The fused permutation takes both groups of parameters on one MID.
    DuelInk=Split ? UMaterialInstanceDynamic::Create(Pass,this) : MeadowGrade.Get();
    if (Split && !GradeOnly) Settings.AddBlendable(DuelInk.Get(),1.f);
    auto Tag=[](UPrimitiveComponent* Part,int32 Value)
    {
        Part->SetRenderCustomDepth(true);
        Part->SetCustomDepthStencilValue(Value);
    };
    Tag(Player->GetMesh(),211);
    Tag(Knight->GetMesh(),212);
    Tag(Player->Blade,213);
    Tag(Knight->Blade,214);
    Sun->SetUseTemperature(true);
    Moon->SetLightColor(FLinearColor(.64f,.79f,1.f));
    Settings.bOverride_MotionBlurAmount=true;
    Settings.MotionBlurAmount=.13f;
    Settings.bOverride_BloomIntensity=true;
    Settings.BloomIntensity=.29f;
    UpdateBladeInk();
}

void URTPSMeadowDirector::UpdatePalette()
{
    const float Dusk=FMath::SmoothStep(.25f,.45f,Display);
    const float Night=FMath::SmoothStep(.45f,.50f,Display);
    // Spherical interpolation avoids a collapsed light direction at the horizon.
    const FVector Key=-FQuat::Slerp(Sun->GetComponentQuat(),Moon->GetComponentQuat(),Night).GetForwardVector();
    // World space, surface to light. KeyDir.a enables the override only in this world.
    auto* Lighting=GetWorld()->GetParameterCollectionInstance(MeadowLighting);
    auto Publish=[Lighting](FName Name,const FVector& Toward,float W)
    {
        Lighting->SetVectorParameterValue(Name,FLinearColor(Toward.X,Toward.Y,Toward.Z,W));
    };
    Publish(TEXT("SunDir"),-Sun->GetForwardVector(),Sun->Intensity);
    Publish(TEXT("MoonDir"),-Moon->GetForwardVector(),Moon->Intensity);
    Publish(TEXT("KeyDir"),Key,1.f);
    // Adjacent row centers in T_MeadowCelRamp. Leave the artist's per-row tint
    // and contrast overrides in the collection untouched.
    Lighting->SetScalarParameterValue(TEXT("RampPhase"),Dusk+Night);
    if (auto* Grass=GetWorld()->GetSubsystem<URTPSVegetationGridSubsystem>())
        Grass->SetMeadowLeafLighting(FLinearColor(Key.X,Key.Y,Key.Z),Dusk+Night);
    if (!MeadowGrade || !DuelInk) return;
    MeadowGrade->SetScalarParameterValue(TEXT("Bands"),.63f+.16f*Night);
    MeadowGrade->SetScalarParameterValue(TEXT("Feather"),.17f-.06f*Night);
    MeadowGrade->SetScalarParameterValue(TEXT("KeyThreshold"),.11f-.23f*Night);
    MeadowGrade->SetScalarParameterValue(TEXT("Grade"),.76f-.24f*Dusk-.13f*Night);
    MeadowGrade->SetScalarParameterValue(TEXT("Haze"),.14f-.11f*Night);
    MeadowGrade->SetScalarParameterValue(TEXT("Ink"),.3f-.17f*Night);
    DuelInk->SetScalarParameterValue(TEXT("Dusk"),Dusk);
    DuelInk->SetScalarParameterValue(TEXT("Night"),Night);
}

void URTPSMeadowDirector::UpdateBladeInk()
{
    if (!DuelInk) return;
    const auto* Blade=Knight->Blade.Get();
    // Only a live anticipation pose widens the contour, never the damage sweep.
    const float Tell=Blade->Tell ? 1.f : 0.f;
    const float FlameWeight=Blade->IsFlaming() ? 1.f : 0.f;
    if (LastWindup!=Tell) DuelInk->SetScalarParameterValue(TEXT("Windup"),Tell);
    if (LastFlaming!=FlameWeight) DuelInk->SetScalarParameterValue(TEXT("Flaming"),FlameWeight);
    LastWindup=Tell;
    LastFlaming=FlameWeight;
}
