#pragma once
#include "PileSurface.h"

namespace PileSurface
{
    class World final : public Scene
    {
    public:
        explicit World(RE::Actor* actor);
        bool Pick(Point from, Point to, Hit& hit) const override;
        bool Ready() const { return world && scale > 0.f; }

    private:
        RE::bhkWorld* world{};
        std::uint32_t filter{};
        float scale{};
    };
}
