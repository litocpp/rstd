module;
#include <rstd/macro.hpp>
export module rstd.thread.thread;

#if RSTD_WASM_SINGLE_THREAD
export import :id;
export namespace rstd::thread { auto current_id() -> ThreadId; }
#else
export import :types;
export import :current;
#endif
