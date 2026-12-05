#include "runtime/fixes/PhysicsLayout.hpp"

namespace brunner::runtime::fixes::layout
{
    void PhysicsBody::rescale(float ratio, const Vector4& gravity)
    {
        const float squared = ratio * ratio;
        for (std::size_t axis = 0; axis < Linear.size(); axis++)
        {
            Linear[axis] *= ratio;
            Angular[axis] *= ratio;
            Motion[axis] *= ratio;
            // The impulse holds a step of gravity, which goes with the step's square.
            Impulse[axis] = (Impulse[axis] - gravity[axis]) * ratio + gravity[axis] * squared;
        }
        ImpulseSquared *= squared;
    }

    void PhysicsWorld::rescale(float dt)
    {
        if (Step > 0.f && Step != dt)
        {
            const float ratio = dt / Step;
            const bjit::Address end = bjit::toAddress(BodyListEnd);
            bjit::Pointer32<PhysicsBody> body = FirstBody;
            for (int i = 0; body && body.Value != end && i < 4096; i++, body = body->Next)
            {
                body->rescale(ratio, GravityStep);
            }
        }
        Step = dt;
        Rate = 1.f / dt;
        for (std::size_t axis = 0; axis < Gravity.size(); axis++)
        {
            GravityStep[axis] = Gravity[axis] * dt * dt;
        }
    }
}
