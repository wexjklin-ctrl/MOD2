#pragma once
#include "ll/api/mod/NativeMod.h"
namespace brphys {
class Brphys {
public:
    static Brphys& getInstance();
    Brphys() : mSelf(*ll::mod::NativeMod::current()) {}
    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
    bool load();
    bool enable();
    bool disable();
private:
    ll::mod::NativeMod& mSelf;
};
} // namespace brphys
