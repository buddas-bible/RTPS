#include "BossEncounter/RTPSHUDLayout.h"

#include "Dom/JsonObject.h"
#include "Game/RTPSRuntimeTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

int32 FMeadowProfile::Forms(FName Id)
{
    if (Id == TEXT("HeroHP") || Id == TEXT("BossHP") || Id == TEXT("Effects") || FMeadowHotbar::Bar(Id)>=0) return 3;
    if (Id == TEXT("Stamina") || Id == TEXT("Wind")) return 2;
    return 1;
}

FString FMeadowProfile::Path()
{
    const FString& Test = RTPSRuntimeTest::Directory();
    return (Test.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("SaveGames") : Test) / TEXT("MeadowHUD.json");
}

bool FMeadowProfile::Save() const
{
    const auto Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), 1);
    Root->SetNumberField(TEXT("active"), Active);
    Hotbar.Save(*Root);
    for (int32 I=0; I<2; ++I)
    {
        auto Group = MakeShared<FJsonObject>();
        for (const auto& Pair : Presets[I])
        {
            const auto& P = Pair.Value;
            auto Entry = MakeShared<FJsonObject>();
            Entry->SetBoolField(TEXT("moved"), P.bMoved);
            Entry->SetNumberField(TEXT("anchorX"), P.Anchor.X);
            Entry->SetNumberField(TEXT("anchorY"), P.Anchor.Y);
            Entry->SetNumberField(TEXT("offsetX"), P.Offset.X);
            Entry->SetNumberField(TEXT("offsetY"), P.Offset.Y);
            Entry->SetNumberField(TEXT("scale"), P.Scale);
            Entry->SetNumberField(TEXT("opacity"), P.Opacity);
            Entry->SetNumberField(TEXT("form"), P.Form);
            Entry->SetNumberField(TEXT("display"), int32(P.Display));
            Group->SetObjectField(Pair.Key.ToString(), Entry);
        }
        Root->SetObjectField(I ? TEXT("preset2") : TEXT("preset1"), Group);
    }
    FString Data;
    if (!FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Data))) return false;
    const FString File = Path();
    const FString Temp = File + TEXT(".tmp");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    return FFileHelper::SaveStringToFile(Data, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        && IFileManager::Get().Move(*File, *Temp, true);
}

bool FMeadowProfile::Load()
{
    *this = {};
    const FString File = Path();
    if (!IFileManager::Get().FileExists(*File)) return true;
    FString Data;
    TSharedPtr<FJsonObject> Root;
    if (IFileManager::Get().FileSize(*File) > 65536 || !FFileHelper::LoadFileToString(Data, *File) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Root) || !Root) return false;
    double Version, Index;
    if (!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
        !Root->TryGetNumberField(TEXT("active"), Index) || (Index != 0 && Index != 1)) return false;
    Active = int32(Index);
    bool bValid = Hotbar.Load(*Root);
    for (int32 I=0; I<2; ++I)
    {
        const TSharedPtr<FJsonObject>* Group = nullptr;
        if (!Root->TryGetObjectField(I ? TEXT("preset2") : TEXT("preset1"), Group) || !Group || !Group->IsValid())
        {
            bValid = false;
            continue;
        }
        for (const auto& Pair : (*Group)->Values)
        {
            const auto* Entry = Pair.Value->Type == EJson::Object ? Pair.Value->AsObject().Get() : nullptr;
            if (!Entry || Pair.Key.IsEmpty() || Pair.Key.Len()>64) { bValid = false; continue; }
            const FName Id(*Pair.Key, FNAME_Find);
            if (Id.IsNone()) continue;
            auto Number = [Entry](const TCHAR* Key, double Min, double Max, double& Out)
            {
                return Entry->TryGetNumberField(Key, Out) && FMath::IsFinite(Out) && Out >= Min && Out <= Max;
            };
            FMeadowPlacement P;
            double Scale, Alpha, Form, Display;
            if (!Entry->TryGetBoolField(TEXT("moved"), P.bMoved) ||
                !Number(TEXT("anchorX"),0,1,P.Anchor.X) || !Number(TEXT("anchorY"),0,1,P.Anchor.Y) ||
                !Number(TEXT("offsetX"),-1,1,P.Offset.X) || !Number(TEXT("offsetY"),-1,1,P.Offset.Y) ||
                !Number(TEXT("scale"),.5,2,Scale) || !Number(TEXT("opacity"),.19,1,Alpha) ||
                !Number(TEXT("form"),0,Forms(Id)-1,Form) || !Number(TEXT("display"),0,2,Display) ||
                Form != int32(Form) || Display != int32(Display))
            {
                bValid = false;
                continue;
            }
            P.Scale = float(Scale);
            P.Opacity = FMath::Max(.2f,float(Alpha));
            P.Form = int32(Form);
            P.Display = EMeadowDisplay(int32(Display));
            Presets[I].Add(Id,P);
        }
    }
    return bValid;
}
