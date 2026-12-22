#include "BossEncounter/RTPSHotbar.h"
#include "Dom/JsonObject.h"

namespace
{
    using Act = EMeadowAction;
    const TCHAR* const Names[] = {TEXT("Empty"),TEXT("Light"),TEXT("Heavy"),TEXT("Spin"),TEXT("Potion"),
        TEXT("Sword"),TEXT("Lock"),TEXT("FocusSpin")};
    static_assert(UE_ARRAY_COUNT(Names)==int32(Act::Count));
}

FString FMeadowKey::Caption() const
{
    if (!Key.IsValid()) return TEXT("—");
    FString S;
    if (Mods&1) S+=TEXT("C+");
    if (Mods&2) S+=TEXT("S+");
    if (Mods&4) S+=TEXT("A+");
    return S+Key.GetDisplayName(false).ToString();
}

bool FMeadowKey::Allowed(FKey InKey)
{
    const FString Name = InKey.ToString();
    return (Name.Len()==1 && FChar::IsAlpha(Name[0])) || InKey==EKeys::Hyphen || InKey==EKeys::Equals ||
        InKey==EKeys::One || InKey==EKeys::Two || InKey==EKeys::Three || InKey==EKeys::Four ||
        InKey==EKeys::Five || InKey==EKeys::Six || InKey==EKeys::Seven || InKey==EKeys::Eight ||
        InKey==EKeys::Nine || InKey==EKeys::Zero;
}

FMeadowHotbar::FMeadowHotbar()
{
    const FKey Defaults[Width] = {EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five,EKeys::Six,
        EKeys::Seven,EKeys::Eight,EKeys::Nine,EKeys::Zero,EKeys::Hyphen,EKeys::Equals};
    for (int32 I=0; I<Count; ++I) Keys[I] = {Defaults[I%Width],uint8(I/Width)};
    Actions[0]=Act::Light;
    Actions[1]=Act::Heavy;
    Actions[2]=Act::Spin;
    Actions[3]=Act::Potion;
    Actions[4]=Act::Sword;
    Actions[5]=Act::Lock;
    Actions[Width]=Act::FocusSpin;
}

int32 FMeadowHotbar::Find(FMeadowKey Key) const
{
    if (Key.Key.IsValid())
        for (int32 I=0; I<Count; ++I) if (Keys[I]==Key) return I;
    return INDEX_NONE;
}

bool FMeadowHotbar::Bind(int32 Slot, FMeadowKey Key, bool bExchange)
{
    if (bLocked || Slot<0 || Slot>=Count || Key.Mods>7 || (Key.Key.IsValid() && !FMeadowKey::Allowed(Key.Key))) return false;
    const int32 Other = Find(Key);
    if (Other!=INDEX_NONE && Other!=Slot)
    {
        if (!bExchange) return false;
        Keys[Other] = Keys[Slot];
    }
    Keys[Slot] = Key;
    return true;
}

void FMeadowHotbar::Save(FJsonObject& Root) const
{
    TArray<TSharedPtr<FJsonValue>> Slots;
    for (int32 I=0; I<Count; ++I)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("action"),Names[int32(Actions[I])]);
        Row->SetStringField(TEXT("key"), Keys[I].Key.IsValid() ? Keys[I].Key.ToString() : FString());
        Row->SetNumberField(TEXT("mods"),Keys[I].Mods);
        Slots.Add(MakeShared<FJsonValueObject>(Row));
    }
    Root.SetArrayField(TEXT("hotbar"),Slots);
    Root.SetBoolField(TEXT("locked"),bLocked);
}

bool FMeadowHotbar::Load(const FJsonObject& Root)
{
    if (!Root.HasField(TEXT("hotbar"))) return true; // B07 profile
    const TArray<TSharedPtr<FJsonValue>>* Rows;
    FMeadowHotbar Copy;
    if (!Root.TryGetArrayField(TEXT("hotbar"),Rows) || Rows->Num()!=Count ||
        !Root.TryGetBoolField(TEXT("locked"),Copy.bLocked)) return false;
    for (int32 I=0; I<Count; ++I)
    {
        const TSharedPtr<FJsonObject>* Row;
        FString Name,Key;
        double Mods;
        if (!(*Rows)[I]->TryGetObject(Row) || !Row->IsValid() || !(*Row)->TryGetStringField(TEXT("action"),Name) ||
            !(*Row)->TryGetStringField(TEXT("key"),Key) || Key.Len()>12 ||
            !(*Row)->TryGetNumberField(TEXT("mods"),Mods) || !FMath::IsFinite(Mods) ||
            Mods<0 || Mods>7 || Mods!=int32(Mods)) return false;
        int32 A = 0;
        while (A<int32(Act::Count) && Name!=Names[A]) ++A;
        if (A==int32(Act::Count)) return false;
        Copy.Actions[I]=Act(A);
        Copy.Keys[I] = {FKey(FName(*Key,FNAME_Find)),uint8(Mods)};
        if (!Key.IsEmpty() && (!FMeadowKey::Allowed(Copy.Keys[I].Key) || Copy.Find(Copy.Keys[I])!=I)) return false;
    }
    *this=Copy;
    return true;
}

int32 FMeadowHotbar::Bar(FName Id)
{
    return Id==TEXT("Hotbar1") ? 0 : Id==TEXT("Hotbar2") ? 1 : INDEX_NONE;
}

FVector2D FMeadowHotbar::Size(int32 Form)
{
    const int32 Cols = Form==0 ? Width : Form==1 ? 1 : 4;
    return {Cols*62.,20.+Width/Cols*56.};
}

const TCHAR* FMeadowHotbar::Caption(EMeadowAction Action)
{
    static const TCHAR* const Labels[] = {TEXT(""),TEXT("약공격"),TEXT("강공격"),TEXT("회전"),TEXT("회복약"),
        TEXT("한손검"),TEXT("락온"),TEXT("집중참")};
    return Labels[int32(Action)];
}

const TCHAR* FMeadowHotbar::Reason(EMeadowReject Result)
{
    static const TCHAR* const Labels[] = {TEXT(""),TEXT("빈 슬롯"),TEXT("UI 조작 중"),TEXT("행동 불가"),
        TEXT("한손검 필요"),TEXT("기력 부족"),TEXT("재사용 대기"),TEXT("소진"),TEXT("체력 최대"),TEXT("대상 없음")};
    return Labels[int32(Result)];
}
