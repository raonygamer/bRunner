#pragma once

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::runtime::fixes
{
    // BLACK advances its world a thirtieth of a second each frame, whatever the time the
    // frame took: above the console's 30 frames a second, the game ran fast. The clock now
    // gives each step the time its frame took, at most the thirtieth, so that the game
    // keeps its speed at any frame rate and slows down below 30 as it did on the console.
    // The game's code that counts in steps rather than seconds is fixed beside it, scaled
    // by share().
    class FrameClock
    {
    public:
        // Whether the clock was fixed.
        static bool install(hooks::MidHooks& hooks);

        // The seconds of this frame's step: the real time since the last frame's, at most
        // retailSeconds().
        static float seconds();
        // The seconds of a step at the console's frame rate.
        static float retailSeconds();
        // This frame's step as a share of the console's, from 0 to 1.
        static float share();
        // wait, which the game counts down by the step, rounded up to whole steps of the
        // console's, plus rest: so that what waits keeps the console's cadence. Unchanged
        // at or below the console's frame rate.
        static float wholeFrames(float wait, float rest);
    };

    // Counts what the game does once a step at the console's rate, at a share of it each
    // step.
    class FrameCounter
    {
    public:
        // Whether the count reached a console step.
        bool advance()
        {
            m_Phase += FrameClock::share();
            if (m_Phase < 1.f)
            {
                return false;
            }
            m_Phase -= 1.f;
            return true;
        }

    private:
        float m_Phase = 0.f;
    };
}
