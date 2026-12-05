#pragma once

namespace brunner::hooks
{
    class MidHooks;
}

namespace brunner::runtime::fixes
{
    // BLACK holds each profile message, such as the one for a save, 3.2 seconds, the time a
    // save took on the console's hard disk; here saves take none, and the game waited on
    // the message. Messages now hold a second, and a message does not end while the save it
    // reports is still being written.
    void shortenProfileMessages(hooks::MidHooks& hooks);
}
