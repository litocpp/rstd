#pragma once

#include <rstd/runtime.h>

namespace rstd::panic_
{

class PanicException {
    uint8_t* storage_ {};
    size_t   size_ {};
    size_t   capacity_ {};
    size_t   function_offset_ {};
    size_t   message_offset_ {};
    uint32_t line_;
    uint32_t column_;

public:
    PanicException(uint32_t line, uint32_t column) noexcept: line_(line), column_(column) {}
    PanicException(const PanicException&)                    = delete;
    auto operator=(const PanicException&) -> PanicException& = delete;
    PanicException(PanicException&& other) noexcept
        : storage_(other.storage_),
          size_(other.size_),
          capacity_(other.capacity_),
          function_offset_(other.function_offset_),
          message_offset_(other.message_offset_),
          line_(other.line_),
          column_(other.column_) {
        other.storage_ = nullptr;
    }

    ~PanicException() {
        if (storage_ != nullptr) {
            [[unsafe]] { __rstd_dealloc(storage_, capacity_, alignof(uint8_t)); }
        }
    }

    auto append(const void* bytes, size_t count) noexcept -> bool {
        if (count == 0) return true;
        size_t required;
        if (__builtin_add_overflow(size_, count, &required)) return false;
        if (required > capacity_) {
            size_t capacity = capacity_ <= SIZE_MAX / 2 ? capacity_ * 2 : required;
            if (capacity < required) capacity = required;
            uint8_t* resized;
            [[unsafe]] {
                resized = static_cast<uint8_t*>(
                    __rstd_realloc(storage_, capacity_, alignof(uint8_t), capacity));
            }
            if (resized == nullptr) return false;
            storage_  = resized;
            capacity_ = capacity;
        }
        [[unsafe]] { __builtin_memcpy(storage_ + size_, bytes, count); }
        size_ = required;
        return true;
    }

    auto copy_location(const char* file, const char* function) noexcept -> bool {
        [[unsafe]] {
            if (! append(file, __builtin_strlen(file) + 1)) return false;
            function_offset_ = size_;
            if (! append(function, __builtin_strlen(function) + 1)) return false;
        }
        message_offset_ = size_;
        return true;
    }

    auto file_name() const noexcept -> const char* {
        [[unsafe]] { return reinterpret_cast<const char*>(storage_); }
    }
    auto function_name() const noexcept -> const char* {
        [[unsafe]] { return reinterpret_cast<const char*>(storage_ + function_offset_); }
    }
    auto message_data() const noexcept -> const uint8_t* {
        [[unsafe]] { return storage_ + message_offset_; }
    }
    auto message_size() const noexcept -> size_t { return size_ - message_offset_; }
    auto line() const noexcept -> uint32_t { return line_; }
    auto column() const noexcept -> uint32_t { return column_; }
};

} // namespace rstd::panic_
