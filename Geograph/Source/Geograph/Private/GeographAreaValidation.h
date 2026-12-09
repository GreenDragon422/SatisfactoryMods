#pragma once

#include "GeographAreas.h"

namespace GeographAreaValidation
{
bool CanonicalArea(const FGeographArea& Input, FGeographArea& Output);
void BuildValidAreas(const TArray<FGeographArea>& RawAreas, TArray<FGeographArea>& ValidAreas);
}
