#include "PlayerController.hpp"
#include <cmath>
#include <algorithm>

namespace simulation {

void Accelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float accel, float dt) noexcept {
    const float currentSpeed = vel.Dot(wishDir);
    const float addSpeed = wishSpeed - currentSpeed;

    if (addSpeed <= 0.0f) {
        return;
    }

    float accelSpeed = accel * wishSpeed * dt;
    if (accelSpeed > addSpeed) {
        accelSpeed = addSpeed;
    }

    vel += wishDir * accelSpeed;
}

void ApplyFriction(Vec3& vel, float friction, float stopSpeed, float dt) noexcept {
    const float speed = vel.Length2D();
    if (speed < 0.0001f) {
        vel.x = 0.0f;
        vel.y = 0.0f;
        return;
    }

    const float control = (speed < stopSpeed) ? stopSpeed : speed;
    const float drop = control * friction * dt;

    float newSpeed = speed - drop;
    if (newSpeed < 0.0f) {
        newSpeed = 0.0f;
    }

    if (newSpeed != speed) {
        const float scale = newSpeed / speed;
        vel.x *= scale;
        vel.y *= scale;
    }
}

} // namespace simulation
