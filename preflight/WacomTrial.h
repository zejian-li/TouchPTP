#pragma once
// The diagnostics compare strict and effective ID bounds on identical input.
// Select the same compiled profile and startup code as the filter.
#include "../driver/Bindings.h"
#include "WacomId.h"
inline bool TpWacomTrial(TP_PARSER& p, USHORT vid, USHORT pid) {
    for(const auto& rule:TpBindings) {
        if(TpIsExactId(rule.hardwareId,TpWacomHardwareId))
            return TpPrepareProfile(rule,vid,pid,p);
    }
    return false;
}
