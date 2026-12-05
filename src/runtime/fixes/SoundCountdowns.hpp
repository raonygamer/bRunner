#pragma once

namespace bjit
{
    class Recompiler;
}

namespace brunner::runtime::fixes
{
    // BLACK's sound update counts its sounds' delays down by a frame each frame, which ran
    // them short above the console's frame rate. They now count down once a console frame.
    // Needs the frame clock.
    void countSoundsInConsoleFrames(bjit::Recompiler& recompiler);
}
