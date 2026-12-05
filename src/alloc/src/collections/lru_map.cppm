export module rstd.alloc:collections.lru_map;
import :boxed;
import :vec;
import :collections.hash_map;
import rstd.core;

using namespace rstd::prelude;

export namespace alloc::collections
{

/// A map ordered by access, with explicit eviction by the caller.
/// Structural mutations invalidate borrowed values.
template<typename K,
         typename V,
         typename S  = rstd::hash::RandomState,
         typename Eq = DefaultHashEqual<K>,
         typename A  = ::alloc::Global>
class [[safety::owner]] LruMap {
    static constexpr usize none_ = usize::MAX;

    struct Stored {
        u64       hash;
        K         key;
        Option<V> value;

        Stored(u64 hash, K&& key, V&& value)
            : hash(hash), key(rstd::move(key)), value(Some(rstd::move(value))) {}
    };

    using Entry = ::alloc::boxed::Box<Stored, A>;
    struct Slot {
        Option<Entry> entry;
        usize         older { none_ };
        usize         newer { none_ };
    };

    ::alloc::vec::Vec<Slot, A> slots_;
    HashTable<usize, A>        index_;
    S                          hasher_;
    Eq                         equal_;
    usize                      oldest_ { none_ };
    usize                      newest_ { none_ };
    usize                      free_ { none_ };

    auto find_slot(const K& key) const -> Option<usize>
        requires rstd::hash::HashableBy<K, S>
    {
        const auto hash  = rstd::hash::hash_one(hasher_, key);
        auto       found = index_.find(hash, [&](usize slot) {
            const auto& entry = **slots_[slot].entry;
            return entry.hash == hash && equal_(entry.key, key);
        });
        if (found.is_none()) return None();
        return Some(usize(**found));
    }

    void unlink(usize slot) noexcept {
        const auto older = slots_[slot].older;
        const auto newer = slots_[slot].newer;
        if (older == none_)
            oldest_ = newer;
        else
            slots_[older].newer = newer;
        if (newer == none_)
            newest_ = older;
        else
            slots_[newer].older = older;
    }

    void append_newest(usize slot) noexcept {
        slots_[slot].older = newest_;
        slots_[slot].newer = none_;
        if (newest_ == none_)
            oldest_ = slot;
        else
            slots_[newest_].newer = slot;
        newest_ = slot;
    }

    void touch_slot(usize slot) noexcept {
        if (slot == newest_) return;
        unlink(slot);
        append_newest(slot);
    }

    auto remove_slot(usize slot) -> Entry {
        auto entry = index_.find_entry((**slots_[slot].entry).hash, [slot](usize value) {
            return slot == value;
        });
        rstd::move(*entry).erase();
        unlink(slot);
        auto removed       = slots_[slot].entry.take();
        slots_[slot].newer = free_;
        free_              = slot;
        return rstd::move(removed).unwrap();
    }

public:
    LruMap()
        requires rstd::hash::HashBuilder<S> && rstd::mtp::init<S> && rstd::mtp::init<Eq> &&
                     rstd::mtp::init<A>
        : slots_(), index_(), hasher_(), equal_() {}

    LruMap(S hasher, Eq equal, A allocator)
        requires rstd::hash::HashBuilder<S> && rstd::alloc::CloneableAllocator<A>
        : slots_(rstd::alloc::clone_allocator(allocator)),
          index_(rstd::move(allocator)),
          hasher_(rstd::move(hasher)),
          equal_(rstd::move(equal)) {}

    LruMap(const LruMap&)                    = delete;
    auto operator=(const LruMap&) -> LruMap& = delete;

    LruMap(LruMap&& other)
        : slots_(rstd::move(other.slots_)),
          index_(rstd::move(other.index_)),
          hasher_(rstd::move(other.hasher_)),
          equal_(rstd::move(other.equal_)),
          oldest_(rstd::exchange(other.oldest_, none_)),
          newest_(rstd::exchange(other.newest_, none_)),
          free_(rstd::exchange(other.free_, none_)) {}

    auto len() const noexcept -> usize { return index_.len(); }
    auto is_empty() const noexcept -> bool { return index_.is_empty(); }

    auto peek(const K& key) const [[clang::lifetimebound]] -> Option<rstd::ref<V>>
        requires rstd::hash::HashableBy<K, S>
    {
        auto slot = find_slot(key);
        if (slot.is_none()) return None();
        return Some(rstd::ref<V>::from_ref(*(**slots_[*slot].entry).value));
    }

    /// Borrows a value mutably without changing its position in the access order.
    auto peek_mut(const K& key) [[clang::lifetimebound]] -> Option<rstd::mut_ref<V>>
        requires rstd::hash::HashableBy<K, S>
    {
        auto slot = find_slot(key);
        if (slot.is_none()) return None();
        return Some(rstd::mut_ref<V>::from_ref(*(**slots_[*slot].entry).value));
    }

    auto get(const K& key) [[clang::lifetimebound]] -> Option<rstd::ref<V>>
        requires rstd::hash::HashableBy<K, S>
    {
        auto slot = find_slot(key);
        if (slot.is_none()) return None();
        touch_slot(*slot);
        return Some(rstd::ref<V>::from_ref(*(**slots_[*slot].entry).value));
    }

    auto touch(const K& key) -> bool
        requires rstd::hash::HashableBy<K, S>
    {
        auto slot = find_slot(key);
        if (slot.is_none()) return false;
        touch_slot(*slot);
        return true;
    }

    auto insert(K key, V value) -> Option<V>
        requires rstd::hash::HashableBy<K, S> && rstd::alloc::CloneableAllocator<A>
    {
        static_assert(rstd::mtp::noex_move_v<A>, "LruMap requires a nothrow movable allocator");
        const auto hash    = rstd::hash::hash_one(hasher_, key);
        auto       indexed = index_.entry(
            hash,
            [&](usize slot) {
                const auto& entry = **slots_[slot].entry;
                return entry.hash == hash && equal_(entry.key, key);
            },
            [&](usize slot) {
                return (**slots_[slot].entry).hash;
            });
        if (indexed.is_Occupied()) {
            auto  slot   = indexed.as_Occupied().value.get();
            auto& stored = (**slots_[slot].entry).value;
            struct ReplaceGuard {
                LruMap* map;
                usize   slot;
                ~ReplaceGuard() {
                    if (map) (void)map->remove_slot(slot);
                }
            } guard { this, slot };
            auto previous = stored.take();
            stored.insert(rstd::move(value));
            guard.map = nullptr;
            touch_slot(slot);
            return previous;
        }

        // Keep payloads in stable storage so growing the slot vector never moves existing keys.
        auto entry = Entry::make_in(rstd::alloc::clone_allocator(index_.allocator()),
                                    hash,
                                    rstd::move(key),
                                    rstd::move(value));
        auto slot  = free_;
        if (slot == none_) {
            slot = slots_.len();
            slots_.push(Slot { Some(rstd::move(entry)) });
        } else {
            free_ = slots_[slot].newer;
            slots_[slot].entry.insert(rstd::move(entry));
        }
        rstd::move(indexed.as_Vacant().value).insert(usize(slot));
        append_newest(slot);
        return None();
    }

    auto remove(const K& key) -> Option<V>
        requires rstd::hash::HashableBy<K, S>
    {
        auto slot = find_slot(key);
        if (slot.is_none()) return None();
        auto entry = remove_slot(*slot);
        return entry->value.take();
    }

    auto pop_lru() -> Option<rstd::tuple<K, V>> {
        if (oldest_ == none_) return None();
        auto entry = remove_slot(oldest_);
        return Some(rstd::tuple<K, V>(rstd::move(entry->key), rstd::move(*entry->value)));
    }

    /// Visits entries from oldest to newest and keeps those accepted by the predicate.
    /// The predicate must not modify the map. Kept entries preserve their access order.
    template<typename F>
    void retain(F keep) {
        for (auto slot = oldest_; slot != none_;) {
            const auto  next  = slots_[slot].newer;
            const auto& entry = **slots_[slot].entry;
            if (! keep(entry.key, *entry.value)) (void)remove_slot(slot);
            slot = next;
        }
    }

    /// Drops all entries and retains the map's allocated slot and index storage.
    void clear() {
        index_.clear();
        slots_.clear();
        oldest_ = newest_ = free_ = none_;
    }
};

} // namespace alloc::collections
