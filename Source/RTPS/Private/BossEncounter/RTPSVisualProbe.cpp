#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSMeadowDirector.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CanvasPanel.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/CommandLine.h"

// Controlled lighting study: keep a fixed lens and actor positions. B13 tests HP-driven timing.
struct FRTPSVisualProbe
{
    int32 Frames=0, Stage=-1, Age=0, Burning=0;
    bool Done=false;
    const FVector Eye=FVector(-1590,1530,585);
    const FVector Normal=FVector(-350,50,100), Dry=FVector(-350,550,100);
    const FRotator Aim=(FVector(-230,170,218)-Eye).Rotation();
    FVector Start;
    float Travel=0;
    TArray<FVector> Patch;
    TWeakObjectPtr<ACameraActor> Lens;

    void Finish(URTPSMeadowDirector& D,const TCHAR* Error=nullptr)
    {
        Done=true;
        RTPSRuntimeTest::Emit(TEXT("visual_result"),{{TEXT("map"),D.GetWorld()->GetMapName()},
            {TEXT("result"),Error ? TEXT("FAIL") : TEXT("PASS")},
            {TEXT("failedStep"),Error ? Error : TEXT("")},{TEXT("stage"),LexToString(Stage)}});
    }

    void Tick(URTPSMeadowDirector& D)
    {
        if (Done) return;
        auto* W=D.GetWorld();
        auto* Grid=W->GetSubsystem<URTPSVegetationGridSubsystem>();
        auto& PC=*D.PC;
        auto& K=*D.Knight;
        auto& B=*K.Blade;
        if (!PC.MeadowHUD) return Finish(D,TEXT("hud_missing"));
        auto& UI=*PC.MeadowHUD;
        auto Tip=[&](){return B.GetComponentTransform().TransformPosition(FVector(B.Length,0,0));};
#define B15_TEST(Name,Expr) do { if (!(Expr)) return Finish(D,TEXT(Name)); } while(false)
        if (++Frames>2200) return Finish(D,TEXT("timeout"));
        if (Frames<105) return;
        if (Stage<0)
        {
            B15_TEST("world",W->WorldType==EWorldType::PIE && D.bReady && Grid && PC.MeadowHUD);
            B15_TEST("passes",D.MeadowGrade && D.DuelInk && D.MeadowLighting);
            const auto& Layers=D.Volume->Settings.WeightedBlendables.Array;
            int32 ActivePasses=0;
            for (const auto& Layer:Layers)
            {
                if (Layer.Weight<=0 || !Layer.Object) continue;
                if (Layer.Object==D.MeadowGrade) ++ActivePasses;
                else if (auto* Mat=Cast<UMaterialInterface>(Layer.Object))
                {
                    B15_TEST("duplicate_grade",Mat->GetMaterial()!=D.MeadowGrade->GetMaterial() &&
                        Mat->GetMaterial()->GetName()!=TEXT("M_PP_DuelInk"));
                }
            }
            B15_TEST("SH05_single_pass",ActivePasses==1 && D.Volume->bEnabled && D.Volume->BlendWeight>0 &&
                D.MeadowGrade==D.DuelInk && D.MeadowGrade->Parent &&
                D.MeadowGrade->Parent->GetPathName()==TEXT("/Game/BossEncounter/Direction/MI_PP_MeadowDuel.MI_PP_MeadowDuel"));
            RTPSRuntimeTest::Emit(TEXT("meadow_pass"),{{TEXT("count"),LexToString(ActivePasses)},
                {TEXT("parent"),D.MeadowGrade->Parent->GetPathName()}});
            const auto* Mode=IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth"));
            B15_TEST("custom_depth",Mode && Mode->GetInt()==3);
            auto Mask=[](const UPrimitiveComponent* Part,int32 Id)
            {
                return Part->bRenderCustomDepth && Part->CustomDepthStencilValue==Id && Part->IsVisible();
            };
            B15_TEST("stencils",Mask(D.Player->GetMesh(),211) && Mask(K.GetMesh(),212) &&
                Mask(D.Player->Blade,213) && Mask(&B,214));
            // Exercise a second, distinct in-memory preset without touching the user profile.
            UI.Applied.Presets[1].FindOrAdd(TEXT("BossHP")).Form=1;
            K.Patterns->Stop(TEXT("palette_study"));
            Lens=W->SpawnActor<ACameraActor>(Eye,Aim);
            B15_TEST("camera_spawn",Lens.IsValid());
            PC.SetViewTarget(Lens.Get());
            Stage=0;
            return;
        }
        if (Stage==3)
        {
            if (!Grid->IsBurnt(Normal)) return;
            for (int32 X=-10;X<=-4;++X)
                for (int32 Y=4;Y<=10;++Y)
                {
                    const FVector P(X*100+50,Y*100+50,100);
                    if (Grid->TryIgniteCell(P)) Patch.Add(P);
                }
            B15_TEST("mass_ignite",Patch.Num()>=25);
            ++Stage;
        }
        const TCHAR* VisualStageNames[]={TEXT("morning"),TEXT("sunset"),TEXT("moon_only"),TEXT("waiting"),TEXT("mass_fire")};
        const float Times[]={0,.45f,.5f,0,.5f};
        if (Age++==0)
        {
            D.Light(Times[Stage]);
            B.SetFlaming(Stage==4);
            Travel=0;
            UI.Applied.Active=0;
            UI.UpdateLayout();
            B.Telegraph(ERTPSStrike::Smash,1.15f);
            Start=Tip();
            return;
        }
        Travel=FMath::Max(Travel,float(FVector::Distance(Start,Tip())));
        // SH06. Supply the actual projected edge normal to the numeric shader
        // probe. This is geometry only: no viewport or scene-color readback.
        if (Age>=20 && Age<=50)
        {
            const FVector Guard=B.GetComponentTransform().TransformPosition(FVector(B.Guard,0,0));
            FVector2D BasePx, TipPx;
            int32 Width=0,Height=0;
            PC.GetViewportSize(Width,Height);
            B15_TEST("SH06_projection",PC.ProjectWorldLocationToScreen(Guard,BasePx,true) &&
                PC.ProjectWorldLocationToScreen(Tip(),TipPx,true) && TipPx.X>0 && TipPx.X<Width &&
                TipPx.Y>0 && TipPx.Y<Height && (TipPx-BasePx).Size()>1);
            B15_TEST("SH06_anticipation",B.Tell && !B.bAttacking && B.IsVisible() &&
                D.DuelInk->K2_GetScalarParameterValue(TEXT("Windup"))>.99f &&
                (D.DuelInk->K2_GetScalarParameterValue(TEXT("Flaming"))>.5f)==(Stage==4));
            RTPSRuntimeTest::Emit(TEXT("blade_motion"),{
                {TEXT("stage"),VisualStageNames[Stage]},{TEXT("frame"),LexToString(Age)},
                {TEXT("tipX"),LexToString(TipPx.X)},{TEXT("tipY"),LexToString(TipPx.Y)},
                {TEXT("guardX"),LexToString(BasePx.X)},{TEXT("guardY"),LexToString(BasePx.Y)}});
        }
        // SH01. Change only one light at a time. Leave several rendered frames
        // between publishing the MPC and the editor's numerical shader readback.
        const auto* Lighting=W->GetParameterCollectionInstance(D.MeadowLighting);
        if (Stage<3 && Age<=21)
        {
            if (Age==7 || Age==14 || Age==21)
            {
                D.Light(Times[Stage]);
                if (Age!=21)
                {
                    auto* Source=Age==7 ? D.Sun.Get() : D.Moon.Get();
                    Source->AddWorldRotation(FRotator(0,180,0));
                    D.UpdatePalette();
                }
            }
            if (Age==4 || Age==11 || Age==18)
            {
                FLinearColor SunDir,MoonDir,KeyDir;
                auto Matches=[](const FLinearColor& V,const UDirectionalLightComponent* Source)
                {
                    return FVector(V.R,V.G,V.B).Equals(-Source->GetForwardVector(),.0001)
                        && FMath::IsNearlyEqual(V.A,Source->Intensity);
                };
                B15_TEST("sun_mpc",Lighting->GetVectorParameterValue(TEXT("SunDir"),SunDir) && Matches(SunDir,D.Sun));
                B15_TEST("moon_mpc",Lighting->GetVectorParameterValue(TEXT("MoonDir"),MoonDir) && Matches(MoonDir,D.Moon));
                const FVector Expected=-(Stage<2 ? D.Sun : D.Moon)->GetForwardVector();
                B15_TEST("key_mpc",Lighting->GetVectorParameterValue(TEXT("KeyDir"),KeyDir) && KeyDir.A==1.f &&
                    FVector(KeyDir.R,KeyDir.G,KeyDir.B).Equals(Expected,.0001));
                RTPSRuntimeTest::Emit(TEXT("lighting_sample"),{
                    {TEXT("stage"),VisualStageNames[Stage]},
                    {TEXT("turn"),Age==4 ? TEXT("none") : Age==11 ? TEXT("sun") : TEXT("moon")},
                    {TEXT("sunDir"),SunDir.ToString()},{TEXT("moonDir"),MoonDir.ToString()},
                    {TEXT("keyDir"),KeyDir.ToString()},
                    {TEXT("threshold"),LexToString(D.MeadowGrade->K2_GetScalarParameterValue(TEXT("KeyThreshold")))},
                    {TEXT("feather"),LexToString(D.MeadowGrade->K2_GetScalarParameterValue(TEXT("Feather")))}});
            }
            return;
        }
        // SH02. Sample the two real half-way blends between the preset checks.
        if (Stage<2 && Age==28) D.Light(Stage==0 ? .35f : .475f);
        if (Stage<2 && Age==32)
        {
            float Phase=0;
            B15_TEST("ramp_transition",Lighting->GetScalarParameterValue(TEXT("RampPhase"),Phase) &&
                FMath::IsNearlyEqual(Phase,Stage+.5f,.0001f));
            RTPSRuntimeTest::Emit(TEXT("ramp_transition"),{
                {TEXT("stage"),VisualStageNames[Stage]},{TEXT("phase"),LexToString(Phase)},
                {TEXT("threshold"),LexToString(D.MeadowGrade->K2_GetScalarParameterValue(TEXT("KeyThreshold")))},
                {TEXT("feather"),LexToString(D.MeadowGrade->K2_GetScalarParameterValue(TEXT("Feather")))}});
        }
        if (Stage<2 && Age==36) D.Light(Times[Stage]);
        if (Age!=24 && Age!=50) return;
        const int32 Preset=Age==24 ? 0 : 1;
        const auto* View=PC.PlayerCameraManager.Get();
        B15_TEST("fixed_view",View && PC.GetViewTarget()==Lens.Get() && View->GetCameraLocation().Equals(Eye,1) &&
            View->GetCameraRotation().Equals(Aim,.1));
        FVector2D Pixel;
        int32 X=0,Y=0;
        PC.GetViewportSize(X,Y);
        B15_TEST("tip_projection",PC.ProjectWorldLocationToScreen(Tip(),Pixel,true) &&
            Pixel.X>0 && Pixel.X<X && Pixel.Y>0 && Pixel.Y<Y);
        B15_TEST("hud",UI.IsVisible() && UI.Applied.Active==Preset && UI.ReadElement(TEXT("HeroHP")).bShown &&
            UI.ReadElement(TEXT("BossHP")).bShown && UI.Parts.FindChecked(TEXT("BossHP")).Bounds.GetSize().X>0);
        auto Scalar=[](UMaterialInstanceDynamic* MID,const TCHAR* Name){return MID->K2_GetScalarParameterValue(Name);};
        FLinearColor Key;
        B15_TEST("key_binding",Lighting->GetVectorParameterValue(TEXT("KeyDir"),Key) && Key.A==1.f);
        const FVector Expected=-(Stage<2 ? D.Sun : D.Moon)->GetForwardVector();
        B15_TEST("key_direction",FVector(Key.R,Key.G,Key.B).Equals(Expected,.005));
        B15_TEST("windup",B.Tell && !B.bAttacking && Scalar(D.DuelInk,TEXT("Windup"))>.99f);
        B15_TEST("tip_motion",Age<50 || Travel>4);
        const bool Flaming=Stage==4;
        B15_TEST("flame_mask",B.IsFlaming()==Flaming && (Scalar(D.DuelInk,TEXT("Flaming"))>.5f)==Flaming);
        const auto N=Grid->GetGrassMapSample(Normal), A=Grid->GetGrassMapSample(Dry);
        B15_TEST("types",N.Type==ERTPSGrassType::Normal && A.Type==ERTPSGrassType::Dry);
        const float Backlight=FVector::DotProduct(D.Sun->GetForwardVector(),-Aim.Vector());
        if (Stage==1) B15_TEST("backlight",Backlight>.9f && D.Sun->CastShadows);
        if (Stage==2) B15_TEST("moon_only",!D.FireLight && !B.Embers && D.Sun->Intensity==0 && D.Moon->Intensity>0);
        Burning=0;
        for (const FVector& P:Patch) if (Grid->GetCellAtLocation(P).bBurning) ++Burning;
        const auto* Fire=Grid->FindFireState(Grid->CellCoordinates(Normal));
        const float Scorch=Fire ? Fire->ScorchAmount : 0;
        if (Flaming) B15_TEST("scorch_and_fire",Burning>=25 && Scorch>.95f && !Grid->GetCellAtLocation(Normal).bBurning);
        D.Sample(VisualStageNames[Stage]);
        RTPSRuntimeTest::Emit(TEXT("visual_sample"),{
            {TEXT("normal"),StaticEnum<ERTPSGrassType>()->GetNameStringByValue(int64(N.Type))},
            {TEXT("dry"),StaticEnum<ERTPSGrassType>()->GetNameStringByValue(int64(A.Type))},
            {TEXT("stage"),VisualStageNames[Stage]},{TEXT("preset"),LexToString(Preset+1)},
            {TEXT("eye"),Eye.ToString()},{TEXT("view"),Aim.ToString()},
            {TEXT("tip"),Pixel.ToString()},{TEXT("travel_cm"),LexToString(Travel)},
            {TEXT("boss_hp_bounds"),UI.Parts.FindChecked(TEXT("BossHP")).Bounds.GetSize().ToString()},
            {TEXT("key"),Key.ToString()},{TEXT("sun"),LexToString(D.Sun->Intensity)},
            {TEXT("moon"),LexToString(D.Moon->Intensity)},{TEXT("exposure"),LexToString(D.Volume->Settings.AutoExposureBias)},
            {TEXT("pitch"),LexToString(D.Sun->GetComponentRotation().Pitch)},{TEXT("backlight"),LexToString(Backlight)},
            {TEXT("bands"),LexToString(Scalar(D.MeadowGrade,TEXT("Bands")))},
            {TEXT("feather"),LexToString(Scalar(D.MeadowGrade,TEXT("Feather")))},
            {TEXT("ink"),LexToString(Scalar(D.MeadowGrade,TEXT("Ink")))},
            {TEXT("grade"),LexToString(Scalar(D.MeadowGrade,TEXT("Grade")))},
            {TEXT("night"),LexToString(Scalar(D.DuelInk,TEXT("Night")))},
            {TEXT("windup"),LexToString(Scalar(D.DuelInk,TEXT("Windup")))},
            {TEXT("flame"),LexToString(Scalar(D.DuelInk,TEXT("Flaming")))},
            {TEXT("scorch"),LexToString(Scorch)},{TEXT("burning"),LexToString(Burning)}});
        if (Age==24)
        {
            UI.Applied.Active=1;
            UI.UpdateLayout();
            return;
        }
        B.EndTelegraph();
        if (Stage==4) return Finish(D);
        if (Stage==2) B15_TEST("scorch_source",Grid->TryIgniteCell(Normal));
        ++Stage;
        Age=0;
#undef B15_TEST
    }
};

void URTPSMeadowDirector::StartVisualProbe()
{
    if (!RTPSRuntimeTest::Directory().IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("RTPSVisualTest")))
        VisualProbe=MakeShared<FRTPSVisualProbe>();
}

void URTPSMeadowDirector::VerifyVisuals()
{
    VisualProbe->Tick(*this);
}
#endif
