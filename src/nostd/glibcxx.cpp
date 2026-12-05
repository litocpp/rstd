#include <cstddef>

#if defined(__GLIBCXX__) && defined(_GLIBCXX_VERBOSE_ASSERT)
#include <stdio.h>
#include <stdlib.h>

auto std::__glibcxx_assert_fail(const char* file,
                                int         line,
                                const char* function,
                                const char* condition) noexcept -> void {
    fprintf(stderr,
            "%s:%d: %s: libstdc++ assertion failed: %s\n",
            file != nullptr ? file : "<unknown file>",
            line,
            function != nullptr ? function : "<unknown function>",
            condition != nullptr ? condition : "<unknown condition>");
    abort();
}
#endif
