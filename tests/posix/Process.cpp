#include "../Process.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <print>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace runner::tests
{
    int RunIsolated(const char* executable, const char* suite)
    {
        char option[] = "--suite";
        char* arguments[] = { const_cast<char*>(executable), option, const_cast<char*>(suite), nullptr };
        pid_t child = 0;
        int error = posix_spawnp(&child, executable, nullptr, nullptr, arguments, environ);
        if (error != 0)
        {
            std::println(stderr, "Cannot start {}: {}", suite, std::strerror(error));
            return 1;
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0)
        {
            if (errno != EINTR)
                return 1;
        }
        if (!WIFEXITED(status))
        {
            std::println(stderr, "{} terminated by signal {}", suite, WTERMSIG(status));
            return 1;
        }
        return WEXITSTATUS(status);
    }
}
