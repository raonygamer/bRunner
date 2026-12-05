#pragma once

namespace bjit
{
    class Recompiler;
}

namespace brunner::runtime::fixes
{
    // BLACK's dynamics keep motion per step of a thirtieth of a second: velocities, gravity,
    // damping, limits, joint correction and the count toward rest all assume it. The world
    // now steps by the frame clock's time, its bodies' motion rescaled when the step
    // changes, and what the solver applies once a step is scaled to the step's share.
    // Needs the frame clock.
    void stepPhysicsInFrameTime(bjit::Recompiler& recompiler);

    // Shards and debris move, spin and expire per step the same way, and do so by the
    // frame clock's time too. Needs the frame clock.
    void stepDebrisInFrameTime(bjit::Recompiler& recompiler);
}
