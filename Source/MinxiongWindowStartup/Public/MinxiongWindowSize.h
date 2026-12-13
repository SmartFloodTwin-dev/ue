#pragma once

#include "Math/IntPoint.h"

namespace MinxiongWindow
{
inline constexpr int32 AspectWidth = 17;
inline constexpr int32 AspectHeight = 11;
inline const FIntPoint DefaultWindowSize(1360, 880);
inline const FIntPoint MinimumWindowSize(510, 330);

inline bool HasWindowAspect(FIntPoint Size)
{
    return Size.X > 0 && Size.Y > 0 &&
        FMath::Abs(int64(Size.X) * AspectHeight - int64(Size.Y) * AspectWidth) <= AspectWidth;
}

inline FIntPoint FitWindowAspect(FIntPoint Limit)
{
    const int32 Scale = FMath::Min(Limit.X / AspectWidth, Limit.Y / AspectHeight);
    return FIntPoint(Scale * AspectWidth, Scale * AspectHeight).ComponentMax(MinimumWindowSize);
}
}
