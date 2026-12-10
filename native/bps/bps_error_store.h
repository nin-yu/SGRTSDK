#pragma once

#include "bps_c_api.h"

#include <map>
#include <string>
#include <utility>

namespace bps::contract {

struct ErrorState {
    int code = BPS_OK;
    std::string module = "BPS";
    std::string context;
};

class ThreadErrorStore
{
public:
    void set(BpsHandle handle, int code, const std::string& module, const std::string& context)
    {
        states_[handle] = ErrorState{code, module, context};
    }

    ErrorState get(BpsHandle handle) const
    {
        const auto it = states_.find(handle);
        return it == states_.end() ? ErrorState{} : it->second;
    }

    std::string text(BpsHandle handle) const
    {
        const ErrorState state = get(handle);
        if (state.context.empty()) {
            return "BPS: no error";
        }
        return state.module + ": " + state.context;
    }

private:
    std::map<BpsHandle, ErrorState> states_;
};

inline ThreadErrorStore& threadErrorStore()
{
    thread_local ThreadErrorStore store;
    return store;
}

} // namespace bps::contract
