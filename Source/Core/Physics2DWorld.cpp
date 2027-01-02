#include "Core/Physics2DWorld.hpp"

#include <box2d/box2d.h>

namespace Pi {

Physics2DWorld::Physics2DWorld(float gravityX, float gravityY)
    : world_(std::make_unique<b2World>(b2Vec2(gravityX, gravityY))) {
}

Physics2DWorld::~Physics2DWorld() = default;

b2Body* Physics2DWorld::CreateBoxBody(float x, float y, float halfW, float halfH, bool dynamicBody, float density, float restitution) {
    if (!world_) return nullptr;
    b2BodyDef bodyDef;
    bodyDef.type = dynamicBody ? b2_dynamicBody : b2_staticBody;
    bodyDef.position.Set(x, y);
    b2Body* body = world_->CreateBody(&bodyDef);

    b2PolygonShape box;
    box.SetAsBox(halfW, halfH);

    b2FixtureDef fixtureDef;
    fixtureDef.shape = &box;
    fixtureDef.density = dynamicBody ? density : 0.0f;
    fixtureDef.friction = 0.4f;
    fixtureDef.restitution = restitution;
    body->CreateFixture(&fixtureDef);
    return body;
}

void Physics2DWorld::Step(float dt, int32_t velocityIterations, int32_t positionIterations) {
    if (world_ && dt > 0.0f) {
        world_->Step(dt, velocityIterations, positionIterations);
    }
}

std::array<float, 2> Physics2DWorld::GetBodyPosition(const b2Body* body) const {
    if (!body) return {0.0f, 0.0f};
    const b2Vec2 p = body->GetPosition();
    return {p.x, p.y};
}

float Physics2DWorld::GetBodyAngle(const b2Body* body) const {
    return body ? body->GetAngle() : 0.0f;
}

void Physics2DWorld::DestroyBody(b2Body* body) {
    if (world_ && body) {
        world_->DestroyBody(body);
    }
}

} // namespace Pi
