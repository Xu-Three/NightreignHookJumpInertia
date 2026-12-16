#pragma once
#include "PrecisionAPI.h"

namespace PileContact
{
    void Install(PRECISION_API::IVPrecision1* api);
    void Strike(std::uint32_t serial);
    void Event(std::string_view tag);
    void After(const PRECISION_API::PrecisionHitData& hit, const RE::HitData& data);
    void Reset();
    void Tick();
}
