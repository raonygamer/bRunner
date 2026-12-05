#pragma once

namespace bjit
{
    class Recompiler;
}

namespace brunner::runtime::fixes
{
    // BLACK ends each frame by giving its other threads the console's one processor: while
    // it waits for its loader, by sleeping 16 or 6 milliseconds, and otherwise a millisecond
    // every third frame. The game's threads have processors of their own here, and the
    // sleeps only cost the frames their time; the wait now returns at once.
    void skipLoaderWait(bjit::Recompiler& recompiler);
}
