#pragma once
#include <ctime>
#include "../Value.h"

namespace ai
{
    class InvalidTargetValue : public BoolCalculatedValue, public Qualified
    {
    public:
        InvalidTargetValue(PlayerbotAI* ai) : BoolCalculatedValue(ai), invalidSince(0) {}

    public:
        virtual bool Calculate();

    private:
        time_t invalidSince; ///< First check on which the target looked invalid.
    };
}
