#include "../Check.hpp"

#include <runner/platform/Gamepads.hpp>

#include <SDL3/SDL.h>

#include <array>

namespace runner::tests
{
    namespace
    {
        /// Send contacts through the same SDL watch as a connected pad.
        const TestCase TouchSamples("Controller touch reports keep position, time and finger identity", []
        {
            auto pads = platform::Gamepads::Open();
            RUNNER_CHECK(pads);
            if (!pads)
                return;
            constexpr SDL_JoystickID Device = 0x7ffffffe;
            constexpr std::array Types = { SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN, SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION, SDL_EVENT_GAMEPAD_TOUCHPAD_UP };
            for (unsigned i = 0; i < Types.size(); ++i)
            {
                SDL_Event event = {};
                event.type = Types[i];
                event.gtouchpad.timestamp = 1'000'000 + i;
                event.gtouchpad.which = Device;
                event.gtouchpad.finger = 1;
                event.gtouchpad.x = .25f * i;
                event.gtouchpad.y = .625f;
                event.gtouchpad.pressure = i < 2 ? .5f : 0.f;
                RUNNER_CHECK(SDL_PushEvent(&event));
            }
            std::array<ControllerEvent, 64> events;
            unsigned seen = 0;
            while (const auto count = pads->TakeEvents(events))
            {
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto& sample = events[i];
                    if (sample.Device != Device)
                        continue;
                    RUNNER_CHECK(sample.Value == 1);
                    RUNNER_CHECK(sample.Down == (seen == 0));
                    RUNNER_CHECK(sample.Type == (seen < 2 ? ControllerEvent::Kind::Touch : ControllerEvent::Kind::ReleaseTouch));
                    RUNNER_CHECK(sample.Nanoseconds == 1'000'000 + seen);
                    RUNNER_CHECK(sample.Reading[0] == .25f * seen);
                    RUNNER_CHECK(sample.Reading[1] == .625f);
                    RUNNER_CHECK(sample.Reading[2] == (seen < 2 ? .5f : 0.f));
                    ++seen;
                }
                if (count < events.size())
                    break;
            }
            RUNNER_CHECK(seen == Types.size());
        });
    }
}
