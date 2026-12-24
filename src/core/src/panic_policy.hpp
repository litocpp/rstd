#pragma once

#if (defined(RSTD_PANIC_UNWIND) && RSTD_PANIC_UNWIND) ||          \
    (defined(LITO_FEAT_PANIC_UNWIND) && LITO_FEAT_PANIC_UNWIND && \
     ! defined(LITO_COMPILER_EXTENSION))
#define RSTD_PANIC_HAS_UNWIND 1
#else
#define RSTD_PANIC_HAS_UNWIND 0
#endif
