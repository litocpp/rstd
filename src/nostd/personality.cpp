#include "exception_abi.hpp"

#include <stdlib.h>

extern "C" [[noreturn]]
void __cxa_call_terminate(void*) noexcept;

namespace
{

using rstd_nostd::Exception;

constexpr uint8_t omitted = 0xff;

struct Cursor {
    const uint8_t* pos;

    template<typename T>
    auto read() noexcept -> T {
        T value;
        [[unsafe]] {
            __builtin_memcpy(&value, pos, sizeof(T));
            pos += sizeof(T);
        }
        return value;
    }

    auto leb(bool sign = false) noexcept -> uintptr_t {
        uintptr_t          value = 0;
        constexpr unsigned bits  = sizeof(value) * 8;
        for (unsigned shift = 0; shift < bits; shift += 7) {
            auto byte = read<uint8_t>();
            value |= uintptr_t(byte & 0x7f) << shift;
            if (byte & 0x80) continue;
            if (sign && (byte & 0x40) && shift + 7 < bits) value |= ~uintptr_t(0) << (shift + 7);
            return value;
        }
        abort();
    }

    auto sleb() noexcept -> intptr_t { return static_cast<intptr_t>(leb(true)); }

    auto scalar(uint8_t format) noexcept -> uintptr_t {
        switch (format) {
        case 0x00: return read<uintptr_t>();
        case 0x01: return leb();
        case 0x02: return read<uint16_t>();
        case 0x03: return read<uint32_t>();
        case 0x04: return read<uint64_t>();
        case 0x09: return leb(true);
        case 0x0a: return static_cast<uintptr_t>(read<int16_t>());
        case 0x0b: return static_cast<uintptr_t>(read<int32_t>());
        case 0x0c: return static_cast<uintptr_t>(read<int64_t>());
        default: abort();
        }
    }

    auto address(uint8_t encoding, [[maybe_unused]] _Unwind_Context* context) noexcept
        -> uintptr_t {
        uintptr_t start;
        [[unsafe]] { start = reinterpret_cast<uintptr_t>(pos); }
        auto value = scalar(encoding & 0x0f);
        if (! value) return 0;
        switch (encoding & 0x70) {
        case 0x00: break;
        case 0x10: value += start; break;
#if ! defined(__wasm__)
#if ! defined(__APPLE__)
        case 0x20: value += _Unwind_GetTextRelBase(context); break;
        case 0x30: value += _Unwind_GetDataRelBase(context); break;
#endif
        case 0x40: value += _Unwind_GetRegionStart(context); break;
#endif
        default: abort();
        }
        if (encoding & 0x80) {
            [[unsafe]] {
                return Cursor { reinterpret_cast<const uint8_t*>(value) }.read<uintptr_t>();
            }
        }
        return value;
    }
};

struct TypeTable {
    uint8_t        encoding;
    const uint8_t* end;

    auto lookup(uintptr_t index, _Unwind_Context* context) const noexcept -> const std::type_info* {
        if (! end) abort();
        uintptr_t width;
        switch (encoding & 0x0f) {
        case 0x00: width = sizeof(void*); break;
        case 0x02:
        case 0x0a: width = 2; break;
        case 0x03:
        case 0x0b: width = 4; break;
        case 0x04:
        case 0x0c: width = 8; break;
        default: abort();
        }
        [[unsafe]] {
            Cursor entry { end - index * width };
            return reinterpret_cast<const std::type_info*>(entry.address(encoding, context));
        }
    }
};

struct LandingPad {
    uintptr_t ip;
    int       selector;
    void*     adjusted;
};

auto select_action(_Unwind_Context*   context,
                   _Unwind_Exception* unwind,
                   Exception*         native,
                   _Unwind_Action     actions,
                   const TypeTable&   types,
                   uintptr_t          pad,
                   const uint8_t*     first) noexcept -> LandingPad {
    bool   cleanup = ! first;
    Cursor action { first };
    while (action.pos) {
        auto filter = action.sleb();
        if (! filter) {
            cleanup = true;
        } else if (filter < 0) {
            // Negative filters describe pre-C++17 dynamic exception specifications.
            if (! (actions & _UA_FORCE_UNWIND)) __cxa_call_terminate(unwind);
        } else if (actions & (_UA_SEARCH_PHASE | _UA_HANDLER_FRAME | _UA_FORCE_UNWIND)) {
            auto* caught = types.lookup(static_cast<uintptr_t>(filter), context);
            [[unsafe]] {
                void* object   = native ? native + 1 : nullptr;
                void* adjusted = object;
                if (! caught || (native && ! (actions & _UA_FORCE_UNWIND) &&
                                 rstd_nostd::matches(caught, native->type, object, adjusted)))
                    return { pad, static_cast<int>(filter), adjusted };
            }
        }
        // The signed displacement is relative to its own first byte.
        auto* link  = action.pos;
        auto  delta = action.sleb();
        if (! delta) break;
        [[unsafe]] { action.pos = link + delta; }
    }
    if (cleanup && (actions & _UA_CLEANUP_PHASE)) return { pad, 0, nullptr };
    return {};
}

struct CallSites {
    Cursor         entries;
    const uint8_t* actions;
    TypeTable      types;
    uintptr_t      base;
    uint8_t        format;

    auto action(uintptr_t index) const noexcept -> const uint8_t* {
        [[unsafe]] { return index ? actions + (index - 1) : nullptr; }
    }
};

auto read_call_sites(Cursor table, uintptr_t region, _Unwind_Context* context) noexcept
    -> CallSites {
    auto      encoding = table.read<uint8_t>();
    auto      base     = encoding == omitted ? region : table.address(encoding, context);
    TypeTable types { table.read<uint8_t>(), nullptr };
    if (types.encoding != omitted) {
        auto distance = table.leb();
        [[unsafe]] { types.end = table.pos + distance; }
    }
    auto           format = table.read<uint8_t>();
    auto           length = table.leb();
    const uint8_t* action_table;
    [[unsafe]] { action_table = table.pos + length; }
    return { table, action_table, types, base, format };
}

#if defined(__wasm__)
} // namespace

auto rstd_nostd::wasm_selector(_Unwind_Exception* unwind,
                               const uint8_t*     lsda,
                               uintptr_t          index) noexcept -> int {
    auto sites = read_call_sites({ lsda }, 0, nullptr);
    // Wasm EH uses pairs of landing pad index and action offset, not native PC ranges.
    while (sites.entries.pos < sites.actions) {
        auto pad    = sites.entries.leb();
        auto action = sites.entries.leb();
        if (pad != index) continue;
        [[unsafe]] {
            auto* native =
                unwind->exception_class == exception_class ? from_unwind(unwind) : nullptr;
            auto result = select_action(
                nullptr, unwind, native, _UA_SEARCH_PHASE, sites.types, pad, sites.action(action));
            if (native && result.selector) native->adjusted = result.adjusted;
            return result.selector;
        }
    }
    __cxa_call_terminate(unwind);
}
#else
auto scan(_Unwind_Context*   context,
          _Unwind_Exception* unwind,
          Exception*         native,
          _Unwind_Action     actions) noexcept -> LandingPad {
    Cursor table;
    [[unsafe]] {
        table.pos = reinterpret_cast<const uint8_t*>(_Unwind_GetLanguageSpecificData(context));
    }
    if (! table.pos) return {};

    int  before = 0;
    auto ip     = _Unwind_GetIPInfo(context, &before);
    auto region = _Unwind_GetRegionStart(context);
    auto offset = ip - region - (before ? 0 : 1);
    auto sites  = read_call_sites(table, region, context);
    while (sites.entries.pos < sites.actions) {
        auto start = sites.entries.scalar(sites.format);
        auto size  = sites.entries.scalar(sites.format);
        auto pad   = sites.entries.scalar(sites.format);
        auto index = sites.entries.leb();
        if (offset < start) break;
        if (offset - start >= size) continue;
        if (! pad) return {};
        return select_action(
            context, unwind, native, actions, sites.types, sites.base + pad, sites.action(index));
    }
    // A gap, unlike an explicit zero landing pad, denotes a non-throwing call.
    __cxa_call_terminate(unwind);
}

} // namespace

extern "C" auto __gxx_personality_v0(int                     version,
                                     _Unwind_Action          actions,
                                     _Unwind_Exception_Class exception_class,
                                     _Unwind_Exception*      unwind,
                                     _Unwind_Context* context) noexcept -> _Unwind_Reason_Code {
    bool search  = actions & _UA_SEARCH_PHASE;
    bool cleanup = actions & _UA_CLEANUP_PHASE;
    bool handler = actions & _UA_HANDLER_FRAME;
    bool forced  = actions & _UA_FORCE_UNWIND;
    if (version != 1 || ! unwind || ! context || search == cleanup ||
        (search && (handler || forced)) || (handler && forced))
        return cleanup && ! search ? _URC_FATAL_PHASE2_ERROR : _URC_FATAL_PHASE1_ERROR;

    auto* native =
        exception_class == rstd_nostd::exception_class ? rstd_nostd::from_unwind(unwind) : nullptr;
    LandingPad pad;
    if (handler && native) {
        [[unsafe]] {
            pad = { reinterpret_cast<uintptr_t>(native->landing_pad),
                    native->selector,
                    native->adjusted };
        }
    } else {
        pad = scan(context, unwind, native, actions);
        if (native && pad.selector) {
            [[unsafe]] {
                native->landing_pad = reinterpret_cast<void*>(pad.ip);
                native->selector    = pad.selector;
                native->adjusted    = pad.adjusted;
            }
        }
    }
    if (handler && (! pad.ip || ! pad.selector)) return _URC_FATAL_PHASE2_ERROR;
    if (! pad.ip) return _URC_CONTINUE_UNWIND;
    if (search) return _URC_HANDLER_FOUND;
    [[unsafe]] {
        _Unwind_SetGR(
            context, __builtin_eh_return_data_regno(0), reinterpret_cast<uintptr_t>(unwind));
    }
    _Unwind_SetGR(context, __builtin_eh_return_data_regno(1), static_cast<uintptr_t>(pad.selector));
    _Unwind_SetIP(context, pad.ip);
    return _URC_INSTALL_CONTEXT;
}
#endif
