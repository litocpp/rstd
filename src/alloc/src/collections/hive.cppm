export module rstd.alloc:collections.hive;
import :alloc;
import :collections.error;
import :vec;

using namespace rstd::prelude;
using rstd::alloc::Allocator;
using rstd::alloc::Layout;
using rstd::sync::atomic::Atomic;
using rstd::sync::atomic::Ordering;

namespace alloc::collections
{

inline auto next_hive_identity() noexcept -> Option<usize> {
    static Atomic<usize> next { usize(1) };
    auto                 identity = next.load(Ordering::Relaxed);
    while (identity != usize::MAX) {
        if (next.compare_exchange_weak(
                identity, identity + usize(1), Ordering::Relaxed, Ordering::Relaxed))
            return Some(identity);
    }
    return None();
}

/// A collection with reusable slots and stable addresses for surviving elements.
export template<typename T, typename A = Global>
    requires rstd::Impled<T, rstd::Sized> && rstd::mtp::drop<T> && (! rstd::mtp::DST<T>) &&
             (! rstd::mtp::is_ref<T>) && (! rstd::mtp::is_const<T>) && rstd::Impled<A, Allocator>
class [[safety::owner]] Hive {
    using Storage = typename mut_ptr<T>::storage_type;
    using Index   = rstd::uint32_t;
    using Mask    = rstd::uint64_t;

    static constexpr Index    NONE  = rstd::u32::MAX.to_primitive();
    static constexpr unsigned SLOTS = [] {
        constexpr auto target = 4096 / (sizeof(Storage) + sizeof(Index));
        return target == 0 ? 1u : target > 64 ? 64u : static_cast<unsigned>(target);
    }();
    static constexpr Index MAX_BLOCKS = NONE / SLOTS;
    static constexpr Mask  SLOT_MASK  = ~Mask(0) >> (64 - SLOTS);

    struct Block;

    struct Links {
        Block* previous {};
        Block* next {};
    };

    struct Block {
        Links  active;
        Links  available;
        Layout layout;
        byte*  elements {};
        Mask   occupied {};
        Mask   retired {};
        Index  index {};
        Index  generations[SLOTS] {};

        auto free_slots() const noexcept -> Mask { return SLOT_MASK & ~(occupied | retired); }
    };

    template<Links Block::* Member>
    struct Blocks {
        Block* first {};
        Block* last {};

        void push_back(Block* block) noexcept {
            [[unsafe]] {
                auto& links = block->*Member;
                links       = { last, nullptr };
                if (last)
                    (last->*Member).next = block;
                else
                    first = block;
                last = block;
            }
        }

        void push_front(Block* block) noexcept {
            [[unsafe]] {
                auto& links = block->*Member;
                links       = { nullptr, first };
                if (first)
                    (first->*Member).previous = block;
                else
                    last = block;
                first = block;
            }
        }

        void remove(Block* block) noexcept {
            [[unsafe]] {
                auto& links = block->*Member;
                if (links.previous)
                    (links.previous->*Member).next = links.next;
                else
                    first = links.next;
                if (links.next)
                    (links.next->*Member).previous = links.previous;
                else
                    last = links.previous;
                links = {};
            }
        }
    };

    struct Entry {
        Block* block {};
        Index  generation_floor {};
        Index  next_free { NONE };
    };

    vec::Vec<Entry, A>        directory_;
    Blocks<&Block::active>    active_;
    Blocks<&Block::available> available_;
    usize                     len_ {};
    usize                     capacity_ {};
    usize                     identity_ {};
    Index                     free_entry_ { NONE };

    static auto slot_storage(const Block& block, unsigned index) noexcept -> Storage* {
        [[unsafe]] { return reinterpret_cast<Storage*>(block.elements + index * sizeof(Storage)); }
    }

    static auto live_slot(const Block& block, unsigned index) noexcept -> mut_ptr<T> {
        auto* storage = slot_storage(block, index);
        [[unsafe]] {
            if constexpr (! rstd::mtp::same_as<T, u8>) storage = rstd::launder(storage);
            return mut_ptr<T>::from_raw_parts(storage);
        }
    }

    void release_block(Block* block) noexcept {
        [[unsafe]] {
            const auto layout = block->layout;
            rstd::destroy_at(block);
            rstd::as<Allocator>(allocator()).deallocate(block, layout);
        }
    }

    struct PendingBlock {
        Hive&  hive;
        Block* block {};

        ~PendingBlock() {
            if (block) hive.release_block(block);
        }
    };

    auto allocate_block() -> Result<Block*, TryReserveError> {
        auto index = free_entry_;
        if (index == NONE) {
            if (directory_.len() == usize(MAX_BLOCKS))
                return Err(TryReserveError::CapacityOverflow);
            auto reserved = directory_.try_reserve(usize(1));
            if (reserved.is_err()) return Err(reserved.unwrap_err_unchecked());
            index = static_cast<Index>(directory_.len().to_primitive());
        }

        auto storage_layout = Layout::array<T>(usize(SLOTS));
        if (storage_layout.is_none()) return Err(TryReserveError::CapacityOverflow);
        usize offset;
        auto  layout = Layout::make<Block>().extend(*storage_layout, offset);
        if (layout.is_none()) return Err(TryReserveError::CapacityOverflow);
        auto allocation = rstd::as<Allocator>(allocator()).allocate(*layout);
        if (allocation.is_err()) return Err(TryReserveError::AllocError);

        [[unsafe]] {
            auto* storage   = static_cast<byte*>(allocation->pointer);
            auto* block     = rstd::construct_at(reinterpret_cast<Block*>(storage));
            block->layout   = *layout;
            block->elements = storage + offset.to_primitive();
            block->index    = index;
            if (free_entry_ != NONE) {
                const auto floor = directory_[usize(index)].generation_floor;
                for (auto& generation : block->generations) generation = floor;
            }
            return Ok(block);
        }
    }

    void attach_block(Block* block) noexcept {
        if (free_entry_ == NONE) {
            directory_.push(Entry { block });
        } else {
            auto& entry = directory_[usize(free_entry_)];
            free_entry_ = entry.next_free;
            entry       = Entry { block };
        }
        available_.push_back(block);
        capacity_ += usize(SLOTS);
    }

    void erase_slot(Block* block, unsigned index) noexcept {
        [[unsafe]] {
            const auto bit      = Mask(1) << index;
            const auto was_full = block->free_slots() == 0;
            if constexpr (! rstd::mtp::same_as<T, u8>)
                rstd::destroy_at(live_slot(*block, index).as_raw_ptr());
            block->occupied &= ~bit;
            --len_;
            if (block->occupied == 0) active_.remove(block);
            if (block->generations[index] == NONE) {
                block->retired |= bit;
                --capacity_;
            } else if (was_full) {
                available_.push_front(block);
            }
        }
    }

    void release_all() noexcept {
        clear();
        for (usize index; index < directory_.len(); ++index) {
            if (auto* block = directory_[index].block) release_block(block);
        }
    }

    constexpr explicit Hive(A allocator)
        : directory_(vec::Vec<Entry, A>::make_in(rstd::move(allocator))) {}

public:
    /// Identifies one element. A key follows the element when its Hive is moved.
    class Key {
        usize identity_ {};
        Index slot_ {};
        Index generation_ {};

        friend Hive;

        constexpr Key(usize identity, Index slot, Index generation) noexcept
            : identity_(identity), slot_(slot), generation_(generation) {}

    public:
        constexpr Key() noexcept                                     = default;
        constexpr auto operator==(const Key&) const noexcept -> bool = default;
    };

private:
    static auto key_at(usize identity, const Block& block, unsigned index) noexcept -> Key {
        [[unsafe]] { return Key(identity, block.index * SLOTS + index, block.generations[index]); }
    }

    auto locate(Key key) const noexcept -> Block* {
        if (key.identity_ == usize() || key.identity_ != identity_) return nullptr;
        const auto block_index = usize(key.slot_ / SLOTS);
        if (block_index >= directory_.len()) return nullptr;
        auto*      block = directory_[block_index].block;
        const auto index = key.slot_ % SLOTS;
        [[unsafe]] {
            if (! block || (block->occupied & (Mask(1) << index)) == 0 ||
                block->generations[index] != key.generation_)
                return nullptr;
        }
        return block;
    }

    template<bool Mutable>
    class [[safety::borrowed]]
    Iter : public rstd::DefaultInClass<Iter<Mutable>, rstd::iter::Iterator> {
        using Borrow = rstd::mtp::cond<Mutable, mut_ref<T>, ref<T>>;
        struct Cursor {
            Block* block;
            Mask   slots;
        };

        Cursor front_;
        Cursor back_;
        usize  remaining_;
        usize  identity_;

        static auto cursor_at(Block* block) noexcept -> Cursor {
            [[unsafe]] { return { block, block ? block->occupied : 0 }; }
        }

        static auto item(usize identity, Block* block, unsigned index) -> rstd::tuple<Key, Borrow> {
            [[unsafe]] {
                auto pointer = live_slot(*block, index);
                if constexpr (Mutable) {
                    return { key_at(identity, *block, index), pointer.as_mut_ref() };
                } else {
                    return { key_at(identity, *block, index), pointer.as_ptr().as_ref() };
                }
            }
        }

    public:
        using Item                                = rstd::tuple<Key, Borrow>;
        static constexpr bool PROVEN_DOUBLE_ENDED = true;
        static constexpr bool PROVEN_EXACT_SIZE   = true;
        static constexpr bool PROVEN_FUSED        = true;
        static constexpr bool PROVEN_TRUSTED_LEN  = true;

        Iter(Block* front, Block* back, usize remaining, usize identity) noexcept
            : front_(cursor_at(front)),
              back_(cursor_at(back)),
              remaining_(remaining),
              identity_(identity) {}

        Iter(const Iter&)
            requires(! Mutable)
        = default;
        auto operator=(const Iter&) -> Iter&
            requires(! Mutable)
        = default;

        Iter(Iter&& other) noexcept
            : front_(other.front_),
              back_(other.back_),
              remaining_(rstd::exchange(other.remaining_, {})),
              identity_(other.identity_) {}

        auto operator=(Iter&& other) noexcept -> Iter& {
            if (this != rstd::addressof(other)) {
                front_     = other.front_;
                back_      = other.back_;
                remaining_ = rstd::exchange(other.remaining_, {});
                identity_  = other.identity_;
            }
            return *this;
        }

        auto next() -> Option<Item> {
            if (remaining_ == usize()) return None();
            auto* block = front_.block;
            auto  index = static_cast<unsigned>(__builtin_ctzll(front_.slots));
            front_.slots &= front_.slots - 1;
            --remaining_;
            if (front_.slots == 0 && remaining_ != usize()) {
                [[unsafe]] { front_ = cursor_at(block->active.next); }
            }
            return Some(item(identity_, block, index));
        }

        auto next_back() -> Option<Item> {
            if (remaining_ == usize()) return None();
            auto* block = back_.block;
            auto  index = static_cast<unsigned>(63 - __builtin_clzll(back_.slots));
            back_.slots &= ~(Mask(1) << index);
            --remaining_;
            if (back_.slots == 0 && remaining_ != usize()) {
                [[unsafe]] { back_ = cursor_at(block->active.previous); }
            }
            return Some(item(identity_, block, index));
        }

        auto len() const noexcept -> usize { return remaining_; }
        auto size_hint() const noexcept -> rstd::iter::SizeHint {
            return { remaining_, Some(usize(remaining_)) };
        }
    };

public:
    constexpr Hive()
        requires rstd::mtp::init<A>
        : Hive(A {}) {}
    Hive(const Hive&)                    = delete;
    auto operator=(const Hive&) -> Hive& = delete;

    Hive(Hive&& source) noexcept
        : directory_(rstd::move(source.directory_)),
          active_(rstd::exchange(source.active_, {})),
          available_(rstd::exchange(source.available_, {})),
          len_(rstd::exchange(source.len_, {})),
          capacity_(rstd::exchange(source.capacity_, {})),
          identity_(rstd::exchange(source.identity_, {})),
          free_entry_(rstd::exchange(source.free_entry_, NONE)) {}

    auto operator=(Hive&& source) noexcept -> Hive&
        requires rstd::mtp::assign<A&, A&&>
    {
        if (this == rstd::addressof(source)) return *this;
        release_all();
        directory_  = rstd::move(source.directory_);
        active_     = rstd::exchange(source.active_, {});
        available_  = rstd::exchange(source.available_, {});
        len_        = rstd::exchange(source.len_, {});
        capacity_   = rstd::exchange(source.capacity_, {});
        identity_   = rstd::exchange(source.identity_, {});
        free_entry_ = rstd::exchange(source.free_entry_, NONE);
        return *this;
    }

    ~Hive() { release_all(); }

    static auto make() -> Hive
        requires rstd::mtp::init<A>
    {
        return {};
    }
    static auto make_in(A allocator) -> Hive { return Hive(rstd::move(allocator)); }

    static auto try_with_capacity_in(usize capacity, A allocator) -> Result<Hive, TryReserveError> {
        auto hive     = make_in(rstd::move(allocator));
        auto reserved = hive.try_reserve(capacity);
        if (reserved.is_err()) return Err(reserved.unwrap_err_unchecked());
        return Ok(rstd::move(hive));
    }
    static auto try_with_capacity(usize capacity) -> Result<Hive, TryReserveError>
        requires rstd::mtp::init<A>
    {
        return try_with_capacity_in(capacity, A {});
    }
    static auto with_capacity_in(usize capacity, A allocator) -> Hive {
        auto result = try_with_capacity_in(capacity, rstd::move(allocator));
        if (result.is_err()) rstd::panic { "Hive allocation failed" };
        return result.unwrap_unchecked();
    }
    static auto with_capacity(usize capacity) -> Hive
        requires rstd::mtp::init<A>
    {
        return with_capacity_in(capacity, A {});
    }

    auto allocator() const noexcept [[clang::lifetimebound]] -> const A& {
        return directory_.allocator();
    }
    auto len() const noexcept -> usize { return len_; }
    auto capacity() const noexcept -> usize { return capacity_; }
    auto is_empty() const noexcept -> bool { return len_ == usize(); }

    /// Ensures room for additional elements. Empty blocks already allocated remain usable on failure.
    auto try_reserve(usize additional) -> Result<empty, TryReserveError> {
        if (additional > usize(MAX_BLOCKS * SLOTS) - len_)
            return Err(TryReserveError::CapacityOverflow);
        auto required = len_ + additional;
        while (capacity_ < required) {
            auto block = allocate_block();
            if (block.is_err()) return Err(block.unwrap_err_unchecked());
            attach_block(block.unwrap_unchecked());
        }
        return Ok(empty {});
    }

    void reserve(usize additional) {
        if (try_reserve(additional).is_err()) rstd::panic { "Hive allocation failed" };
    }

    /// Constructs at the final address. Constructor exceptions propagate with no new live element.
    template<typename... Args>
        requires rstd::mtp::init<T, Args...>
    auto try_emplace(Args&&... args) -> Result<Key, TryReserveError> {
        if (identity_ == usize()) {
            auto identity = next_hive_identity();
            if (identity.is_none()) return Err(TryReserveError::CapacityOverflow);
            identity_ = *identity;
        }

        auto*        block = available_.first;
        PendingBlock pending { *this };
        if (! block) {
            auto allocated = allocate_block();
            if (allocated.is_err()) return Err(allocated.unwrap_err_unchecked());
            block = pending.block = allocated.unwrap_unchecked();
        }

        [[unsafe]] {
            const auto index       = static_cast<unsigned>(__builtin_ctzll(block->free_slots()));
            auto       destination = mut_ptr<T>::from_raw_parts(slot_storage(*block, index));
            rstd::ptr_::construct(destination, rstd::forward<Args>(args)...);
            if (pending.block) {
                attach_block(block);
                pending.block = nullptr;
            }
            if (block->occupied == 0) active_.push_back(block);
            block->occupied |= Mask(1) << index;
            ++block->generations[index];
            ++len_;
            if (block->free_slots() == 0) available_.remove(block);
            return Ok(key_at(identity_, *block, index));
        }
    }

    template<typename... Args>
        requires rstd::mtp::init<T, Args...>
    auto emplace(Args&&... args) -> Key {
        auto result = try_emplace(rstd::forward<Args>(args)...);
        if (result.is_err()) rstd::panic { "Hive allocation failed" };
        return result.unwrap_unchecked();
    }

    auto insert(T value) -> Key
        requires rstd::mtp::init<T, T&&>
    {
        return emplace(rstd::move(value));
    }

    auto contains(Key key) const noexcept -> bool { return locate(key) != nullptr; }

    [[safety::borrow(shared)]]
    auto get(Key key) const& noexcept [[clang::lifetimebound]] -> Option<ref<T>> {
        auto* block = locate(key);
        if (! block) return None();
        [[unsafe]] { return Some(live_slot(*block, key.slot_ % SLOTS).as_ptr().as_ref()); }
    }
    auto get(Key) const&& -> Option<ref<T>> = delete;

    [[safety::borrow(exclusive), safety::not_invalidating]]
    auto get_mut(Key key) & noexcept [[clang::lifetimebound]] -> Option<mut_ref<T>> {
        auto* block = locate(key);
        if (! block) return None();
        [[unsafe]] { return Some(live_slot(*block, key.slot_ % SLOTS).as_mut_ref()); }
    }

    /// Ends only the lifetime identified by key. The freed slot may be reused.
    auto erase(Key key) noexcept -> bool {
        auto* block = locate(key);
        if (! block) return false;
        erase_slot(block, key.slot_ % SLOTS);
        return true;
    }

    /// Destructs all elements and retains storage for later insertions.
    void clear() noexcept {
        while (auto* block = active_.first) {
            [[unsafe]] {
                erase_slot(block, static_cast<unsigned>(__builtin_ctzll(block->occupied)));
            }
        }
    }

    /// Releases empty element blocks and keeps live elements at their current addresses.
    void trim_capacity() noexcept {
        for (usize index; index < directory_.len(); ++index) {
            auto& entry = directory_[index];
            auto* block = entry.block;
            [[unsafe]] {
                if (! block || block->occupied != 0) continue;
                if (block->free_slots() != 0) available_.remove(block);
                capacity_ -=
                    usize(SLOTS - static_cast<unsigned>(__builtin_popcountll(block->retired)));

                // Remember versions even while the element block is unallocated.
                Index floor = 0;
                for (auto generation : block->generations)
                    if (generation > floor) floor = generation;
                entry = { nullptr, floor, free_entry_ };
                if (floor != NONE) free_entry_ = block->index;
                release_block(block);
            }
        }
    }

    /// Iteration order may change after insertion or erasure. Do not structurally modify the Hive while iterating.
    auto iter() const& noexcept [[clang::lifetimebound]] -> Iter<false> {
        return { active_.first, active_.last, len_, identity_ };
    }
    auto iter() const&& -> Iter<false> = delete;

    [[safety::not_invalidating]]
    auto iter_mut() & noexcept [[clang::lifetimebound]] -> Iter<true> {
        return { active_.first, active_.last, len_, identity_ };
    }
};

} // namespace alloc::collections
