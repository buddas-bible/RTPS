#if UE_BUILD_DEVELOPMENT
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSKnightPatterns.h"
#include "BossEncounter/RTPSMeadowDirector.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Containers/Ticker.h"
#include "DynamicRHI.h"
#include "Engine/World.h"
#include "Game/RTPSRuntimeTest.h"
#include "Grass/RTPSGrassCut.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Misc/FileHelper.h"
#include "NiagaraSystem.h"
#include "RenderTimer.h"
#include "Scalability.h"

// Keep frame records in memory until the last sample. The fixed simulation clock is
// deliberately not used for timing. Each wall interval includes the preceding tick.
struct FMeadowBenchmark
{
    struct FFrame
    {
        double Wall, Game, Render, GPU;
        int32 Burning;
    };
    TArray<FFrame> Rows;
    TWeakObjectPtr<ACameraActor> Lens;
    const FVector Eye=FVector(-1590,1530,585);
    const FRotator Aim=(FVector(-230,170,218)-Eye).Rotation();
    double Last=0;
    int32 TickNo=-180, MassRoots=0, Spawned=0;
    static constexpr int32 Window=120, Ignition=3*Window, Mass=Ignition+24;

    bool Stop(ARTPSBossPlayerController& PC,const TCHAR* Failure)
    {
        auto* Hero=CastChecked<ARTPSHero>(PC.GetPawn());
        int32 X,Y;
        PC.GetViewportSize(X,Y);
        const auto Q=Scalability::GetQualityLevels();
        RTPSRuntimeTest::Emit(TEXT("benchmark"),{
            {TEXT("result"),Failure ? TEXT("FAIL") : TEXT("PASS")},{TEXT("failedStep"),Failure ? Failure : TEXT("")},
            {TEXT("map"),PC.GetWorld()->GetMapName()},{TEXT("gpu"),GRHIAdapterName},
            {TEXT("cpu"),FPlatformMisc::GetCPUBrand()},{TEXT("camera"),Eye.ToString()+TEXT(" ")+Aim.ToString()},
            {TEXT("width"),LexToString(X)},{TEXT("height"),LexToString(Y)},
            {TEXT("quality"),LexToString(Q.ViewDistanceQuality)},{TEXT("resolutionScale"),LexToString(Q.ResolutionQuality)},
            {TEXT("seed"),LexToString(PC.GetWorld()->GetGameState<ARTPSBossGameState>()->AshKnight->Patterns->Definition->Seed)},
            {TEXT("slash"),LexToString(Hero->Blade->GrassRoots)},{TEXT("pressure"),LexToString(Hero->Blade->PressureCount)},
            {TEXT("cut"),LexToString(MassRoots)},{TEXT("pieces"),LexToString(Spawned)}});
        FPlatformMisc::RequestExit(false);
        return false;
    }

    bool Tick(ARTPSBossPlayerController& PC)
    {
        auto* W=PC.GetWorld();
        if (!W || W->bIsTearingDown) return false;
        const double Now=FPlatformTime::Seconds();
        auto& D=*W->GetAuthGameMode<ARTPSBossGameMode>()->Director;
        auto* Grid=W->GetSubsystem<URTPSVegetationGridSubsystem>();
        auto& Blade=*D.Player->Blade;
        if (TickNo==-180)
        {
            if (!D.bReady || !D.DuelInk || !D.MeadowGrade || !Blade.Pieces || !Grid)
                return Stop(PC,TEXT("assets"));
            Rows.Reserve(Mass+90);
            Scalability::FQualityLevels Q;
            Q.SetFromSingleQualityLevel(2);
            Q.ResolutionQuality=100;
            Scalability::SetQualityLevels(Q,true);
            D.Knight->Patterns->Stop(TEXT("benchmark"));
            Lens=W->SpawnActor<ACameraActor>(Eye,Aim);
            if (!Lens.IsValid()) return Stop(PC,TEXT("lens"));
            PC.SetViewTarget(Lens.Get());
        }
        if (TickNo>0)
        {
            if (PC.GetViewTarget()!=Lens.Get() || !PC.PlayerCameraManager->GetCameraLocation().Equals(Eye,1) ||
                !PC.PlayerCameraManager->GetCameraRotation().Equals(Aim,.1)) return Stop(PC,TEXT("camera"));
            Rows.Add(FFrame{(Now-Last)*1000,FPlatformTime::ToMilliseconds(GGameThreadTime),
                FPlatformTime::ToMilliseconds(GRenderThreadTime),FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()),
                Grid->NumBurningCells()});
        }
        Last=Now;
        if (TickNo==Window && !Blade.StartSwing(ERTPSStrike::Light)) return Stop(PC,TEXT("swing"));
        if (TickNo>=Window*2 && TickNo<Ignition)
        {
            // Replay the real lighting curve with the camera held fixed.
            D.Light(.30f+.20f*FMath::SmoothStep(0.f,119.f,float(TickNo-Window*2)));
        }
        if (TickNo==Ignition)
        {
            D.Knight->Blade->SetFlaming(true);
            for (int32 X=-10; X<=-4; ++X)
                for (int32 Y=4; Y<=10; ++Y)
                    if (!Grid->TryIgniteCell(FVector(X*100+50,Y*100+50,100))) return Stop(PC,TEXT("ignite49"));
        }
        if (TickNo==Mass)
        {
            TArray<FRTPSGrassCutPiece> Cut;
            Spawned=RTPSGrassCut::Capture(*D.Player,Blade.Pieces,Cut,FVector(-250,20,100),260);
            MassRoots=Cut.Num();
        }
        if (TickNo==Mass+90)
        {
            FString CSV=TEXT("index,stage,frame,game,render,gpu,burning\n");
            for (int32 I=0; I<Rows.Num(); ++I)
            {
                const auto& R=Rows[I];
                const TCHAR* Label=I<Window ? TEXT("morning") : I<2*Window ? TEXT("swing") :
                    I<Ignition ? TEXT("sunset") : I<Mass ? TEXT("ignition") : TEXT("mass_fire");
                CSV+=FString::Printf(TEXT("%d,%s,%.5f,%.5f,%.5f,%.5f,%d\n"),
                    I,Label,R.Wall,R.Game,R.Render,R.GPU,R.Burning);
            }
            if (!FFileHelper::SaveStringToFile(CSV,*(RTPSRuntimeTest::Directory()/TEXT("frames.csv")),
                FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return Stop(PC,TEXT("write_frames"));
            return Stop(PC,nullptr);
        }
        ++TickNo;
        return true;
    }
};

void StartMeadowBenchmark(ARTPSBossPlayerController& PC)
{
    auto Bench=MakeShared<FMeadowBenchmark>();
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(&PC,[Bench,&PC](float)
    {
        return Bench->Tick(PC);
    }));
}
#endif
