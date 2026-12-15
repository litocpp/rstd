module;
#include <rstd/macro.hpp>

//! The rstd standard library module, re-exporting all public submodules.
export module rstd;
export import rstd.core;
export import rstd.error;
export import :time;
export import :forward;
export import rstd.io;
export import rstd.ffi;
export import :bytes;
export import :random;
export import :path;
export import :panicking;
export import :fs;
export import :fs.walk;
#if RSTD_WASM_SINGLE_THREAD
export import :sync;
export import :alloc.shared_pool;
export import :alloc.shared_tracking;
export import :alloc.budget;
export import rstd.thread.thread;
#elif ! RSTD_OS_UNKNOWN
export import :sync;
export import :thread;
export import :async;
export import :net;
#if LITO_FEAT_ASYNC_DEBUG
export import :async.debug.server;
#endif
export import :os;
export import :process;
export import :signal;
export import :env;
export import :dirs;
export import :alloc;
#endif
