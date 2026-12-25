#include "BossEncounter/RTPSBladeEmbers.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

URTPSBladeEmbers::URTPSBladeEmbers(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    SetCastShadow(false);
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.TickGroup=TG_PostUpdateWork;
}

void URTPSBladeEmbers::Ignite(UMaterialInterface* Material, float Guard, float Tip, float Width)
{
    SetMaterial(0,Material);
    SetMaterial(1,Material);
    TArray<FVector> V;
    TArray<FVector2D> UV;
    TArray<int32> Indices;
    for (FVector Axis : {FVector::RightVector,FVector::UpVector})
    for (float Side : {-1.f,1.f})
    {
        const int32 I=V.Num();
        const FVector Edge=Side*Axis;
        const float Inner=Axis.Y ? Width*.85f : 1.1f;
        V.Append({FVector(Guard,0,0)+Edge*Inner,FVector(Tip,0,0),
            FVector(Tip+9,0,0)+Edge*11,FVector(Guard,0,0)+Edge*(Inner+13)});
        Indices.Append({I,I+1,I+2,I,I+2,I+3});
        UV.Append({{0,0},{1,0},{1,1},{0,1}});
    }
    CreateMeshSection_LinearColor(0,V,Indices,{},UV,{},{},false);
}

void URTPSBladeEmbers::Trail(FVector A,FVector B,FVector Grip)
{
    if (!A.Equals(B,.1f) && Strips.Num()<48) Strips.Add({A,B,Grip,GetWorld()->GetTimeSeconds()});
}

void URTPSBladeEmbers::Spark(FVector Point,FVector Direction)
{
    for (int32 I=0; I<4 && Flecks.Num()<64; ++I)
    {
        FVector V=RNG.VRand()*74-Direction*120;
        V.Z=RNG.FRandRange(95,235);
        Flecks.Add({Point,V,GetWorld()->GetTimeSeconds()});
    }
}

void URTPSBladeEmbers::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta,Type,Tick);
    const double Now=GetWorld()->GetTimeSeconds();
    Strips.RemoveAll([Now](const FStrip& S){return Now-S.Birth>=.095;});
    Flecks.RemoveAllSwap([Now](const FFleck& F){return Now-F.Birth>=.28;});
    if (!Strips.Num() && !Flecks.Num()) { if (GetProcMeshSection(1) && GetProcMeshSection(1)->ProcVertexBuffer.Num()) ClearMeshSection(1); return; }
    // Fixed topology keeps the render proxy alive as segments expire.
    constexpr int32 Capacity=48+64;
    TArray<FVector> V;
    TArray<FLinearColor> Colors;
    V.Init(FVector::ZeroVector,Capacity*4);
    Colors.Init(FLinearColor::Black,Capacity*4);
    const FTransform Inverse=GetComponentTransform().Inverse();
    int32 N=0;
    auto Quad=[&](FVector A,FVector B,FVector C,FVector D,FLinearColor Color)
    {
        for (FVector P : {A,B,C,D})
        {
            V[N]=Inverse.TransformPosition(P);
            Colors[N++]=Color;
        }
    };
    for (const FStrip& S: Strips)
    {
        float W=1-(Now-S.Birth)/.095;
        Quad(S.A,S.B,FMath::Lerp(S.B,S.Grip,.48*W),FMath::Lerp(S.A,S.Grip,.48*W),
            FLinearColor(.51f,.095f,.007f)*W*W);
    }
    for (const FFleck& F: Flecks)
    {
        const double T=Now-F.Birth;
        FVector P=F.Origin+T*F.Velocity-FVector(0,0,490*T*T);
        FVector Tail=P-(F.Velocity-FVector(0,0,980*T))*.029;
        const FVector Width=FVector::CrossProduct(F.Velocity,FVector::UpVector).GetSafeNormal()*.83;
        Quad(P-Width,P+Width,Tail+Width*.25,Tail-Width*.25,FLinearColor(1,.39f,.02f)*(1-T/.28));
    }
    if (GetProcMeshSection(1) && GetProcMeshSection(1)->ProcVertexBuffer.Num())
        UpdateMeshSection_LinearColor(1,V,{},{},Colors,{});
    else
    {
        TArray<FVector2D> UV;
        TArray<int32> Indices;
        UV.Init(FVector2D(-1,0),Capacity*4);
        for (int32 I=0;I<Capacity*4;I+=4) Indices.Append({I,I+1,I+2,I,I+2,I+3});
        CreateMeshSection_LinearColor(1,V,Indices,{},UV,Colors,{},false);
    }
}
