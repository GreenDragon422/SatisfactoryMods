#if WITH_DEV_AUTOMATION_TESTS

#include "GeographAreaValidation.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeographSavedAreaValidationTest,
    "Geograph.Areas.SavedRecordValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeographSavedAreaValidationTest::RunTest(const FString& Parameters)
{
    FGeographArea Valid;
    Valid.Id = FGuid::NewGuid();
    Valid.Name = TEXT("  First valid  ");
    Valid.Min = FVector2D(0, 0);
    Valid.Max = FVector2D(100, 100);
    Valid.IconID = -42;

    TArray<FGeographArea> Raw;
    FGeographArea Invalid = Valid;
    Invalid.Name = TEXT("  ");
    Raw.Add(Invalid); // Invalid duplicate must not claim the ID.
    Raw.Add(Valid);
    FGeographArea Duplicate = Valid;
    Duplicate.Name = TEXT("Later duplicate");
    Raw.Add(Duplicate);

    auto AddInvalid = [&](FGeographArea Area) { Raw.Add(MoveTemp(Area)); };
    Invalid = Valid; Invalid.Id = FGuid(); AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Name.Empty();
    for (int32 Index = 0; Index < 129; ++Index) Invalid.Name.AppendChar(TEXT('x'));
    AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Name = TEXT("bad\tname"); AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Name = FString::Printf(TEXT("bad%cname"), static_cast<TCHAR>(0x7f)); AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Min.X = std::numeric_limits<double>::quiet_NaN(); AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Max.Y = std::numeric_limits<double>::infinity(); AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Min.X = 101; AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Min.X = GeographMapBounds::West - 1; AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Max.Y = GeographMapBounds::South + 1; AddInvalid(Invalid);
    Invalid = Valid; Invalid.Id = FGuid::NewGuid(); Invalid.Max.X = Invalid.Min.X; AddInvalid(Invalid);

    FGeographArea Neighbor = Valid;
    Neighbor.Id = FGuid::NewGuid();
    Neighbor.Name = TEXT("Neighbor");
    Neighbor.IconID = 7;
    Raw.Add(Neighbor);
    const TArray<FGeographArea> Original = Raw;

    TArray<FGeographArea> View;
    GeographAreaValidation::BuildValidAreas(Raw, View);
    TestEqual(TEXT("Only the first valid duplicate and neighbor are visible"), View.Num(), 2);
    if (View.Num() == 2)
    {
        TestTrue(TEXT("Invalid duplicate does not reserve its ID"), View[0].Id == Valid.Id);
        TestEqual(TEXT("First valid name is trimmed and wins"), View[0].Name, FString(TEXT("First valid")));
        TestEqual(TEXT("Negative icon is normalized"), View[0].IconID, INDEX_NONE);
        TestTrue(TEXT("Neighbor remains usable"), View[1].Id == Neighbor.Id && View[1].Name == Neighbor.Name && View[1].IconID == 7);
    }
    TestEqual(TEXT("Raw record count is preserved"), Raw.Num(), Original.Num());
    for (int32 Index = 0; Index < Raw.Num() && Index < Original.Num(); ++Index)
    {
        const FGeographArea& A = Raw[Index];
        const FGeographArea& B = Original[Index];
        const auto SameCoordinate = [](double X, double Y) { return X == Y || (FMath::IsNaN(X) && FMath::IsNaN(Y)); };
        TestTrue(FString::Printf(TEXT("Raw record %d is unchanged"), Index),
            A.Id == B.Id && A.Name == B.Name && A.IconID == B.IconID &&
            SameCoordinate(A.Min.X, B.Min.X) && SameCoordinate(A.Min.Y, B.Min.Y) &&
            SameCoordinate(A.Max.X, B.Max.X) && SameCoordinate(A.Max.Y, B.Max.Y));
    }
    return true;
}

#endif
