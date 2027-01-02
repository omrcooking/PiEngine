#pragma once

#include <array>
#include <cstdint>
#include <memory>

class b2World;
class b2Body;

namespace Pi {

// Phase 4: Box2D v2.4.2 world for 2D / Paper2D scenes ONLY.
// 3D physics remains 100% NVIDIA PhysX 5.13.0.
class Physics2DWorld {
public:
    explicit Physics2DWorld(float gravityX = 0.0f, float gravityY = -9.81f);
    ~Physics2DWorld();

    Physics2DWorld(const Physics2DWorld&) = delete;
    Physics2DWorld& operator=(const Physics2DWorld&) = delete;

    b2Body* CreateBoxBody(float x, float y, float halfW, float halfH, bool dynamicBody, float density = 1.0f, float restitution = 0.2f);
    void Step(float dt, int32_t velocityIterations = 8, int32_t positionIterations = 3);
    std::array<float, 2> GetBodyPosition(const b2Body* body) const;
    float GetBodyAngle(const b2Body* body) const;
    void DestroyBody(b2Body* body);

private:
    std::unique_ptr<b2World> world_;
};

} // namespace Pi
