#include "BossEncounter/RTPSBladeComponent.h"

// Faceted steel, contrasting bevels, a leather grip and brass fittings.
// Dimensions are in the hand's local frame, +X from pommel to point.
void URTPSBladeComponent::BuildSword()
{
    TArray<FVector> Vertices, Normals;
    TArray<FLinearColor> Colors;
    TArray<int32> Indices;
    auto Face = [&](FVector A, FVector B, FVector C, FVector D, FLinearColor Tint)
    {
        const int32 I = Vertices.Num();
        const FVector N = FVector::CrossProduct(D-B, C-A).GetSafeNormal();
        Vertices.Append({A, B, C, D});
        if (!B.Equals(C)) Indices.Append({I,I+1,I+2});
        if (!A.Equals(D)) Indices.Append({I,I+2,I+3});
        for (int32 K = 0; K < 4; ++K) { Colors.Add(Tint); Normals.Add(N); }
    };
    const FLinearColor Steel = bHeavy ? FLinearColor(.15f,.18f,.24f) : FLinearColor(.52f,.67f,.76f);
    const FLinearColor Edge(.86f,.9f,.96f);
    const FLinearColor Gold(.76f,.42f,.11f);
    const FLinearColor Leather(.065f,.034f,.023f);
    auto Ring = [&](float X0, float X1, float Y0, float Y1, float Z0, float Z1, FLinearColor Tint)
    {
        constexpr int32 Sides = 8;
        auto V = [](float X, float Y, float Z, int32 I)
        {
            const float A = 2.f * UE_PI * I / Sides;
            return FVector(X, Y * FMath::Cos(A), Z * FMath::Sin(A));
        };
        for (int32 I = 0; I < Sides; ++I)
            Face(V(X0,Y0,Z0,I), V(X1,Y1,Z1,I), V(X1,Y1,Z1,I+1), V(X0,Y0,Z0,I+1), Tint);
    };
    const float Back = bHeavy ? -30.f : -10.f;
    Ring(Back, Guard, 1.7f,1.9f,1.7f,1.9f, Leather);
    for (float X=Back; X<Guard-2; X+=2.8f)
        Ring(X,X+.45f,2,2,2,2, Leather * 2);
    Ring(Back-6, Back-2, 0,3.3f,0,3.3f, Gold);
    Ring(Back-2, Back, 3.3f,1.8f,3.3f,1.8f, Steel);
    const float Span = bHeavy ? 20.f : 13.f;
    Ring(Guard-4, Guard-2, 2,Span,2,3, Gold);
    Ring(Guard-2, Guard, Span,HalfWidth,3,1, Gold);
    const float Shoulder = Length * .84f;
    for (float Side : {-1.f, 1.f})
    {
        const float H = HalfWidth * Side;
        auto Strip = [&](float X, float X1, float W, float W1)
        {
            const FVector A(X,0,1.45f*W), B(X,H*.72f*W,.72f*W), C(X,H*W,0);
            const FVector D(X1,0,1.45f*W1), E(X1,H*.72f*W1,.72f*W1), F(X1,H*W1,0);
            Face(A,D,E,B,Steel);
            Face(B,E,F,C,Edge);
            Face(A*FVector(1,1,-1),D*FVector(1,1,-1),E*FVector(1,1,-1),B*FVector(1,1,-1),Steel);
            Face(B*FVector(1,1,-1),E*FVector(1,1,-1),F,C,Edge);
        };
        Strip(Guard, Shoulder, 1.f, .76f);
        Strip(Shoulder, Length, .76f, 0.f);
    }
    CreateMeshSection_LinearColor(0, Vertices, Indices, Normals, {}, Colors, {}, false);
}
