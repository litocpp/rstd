module;
#include <rstd/macro.hpp>

export module rstd.alloc:collections.btree_map;
export import :vec;
export import :collections.btree_node;
export import rstd.core;

using ::alloc::boxed::Box;
using ::alloc::vec::Vec;
using namespace rstd::prelude;

template<typename NodeType>
struct BTreeMapFrame {
    NodeType* node;
    usize     index;
};

namespace alloc::collections
{

struct BTreeMapTestAccess;

template<typename K, typename Q>
concept NativePartialOrder = requires(const K& left, const Q& right) {
    { left <=> right } -> rstd::mtp::same_as<rstd::partial_ordering>;
};

template<typename K, typename Q>
concept NativeTreeOrder = (! NativePartialOrder<K, Q>) && (! NativePartialOrder<Q, K>) &&
                          requires(const K& left, const Q& right) {
                              { left < right } -> rstd::mtp::convertible_to<bool>;
                              { right < left } -> rstd::mtp::convertible_to<bool>;
                          };

template<typename K, typename V>
inline constexpr bool tree_eq_noexcept =
    rstd::cmp::NothrowEqualityComparable<K> && rstd::cmp::NothrowEqualityComparable<V>;

template<typename K>
concept TreeKey = rstd::Impled<K, rstd::cmp::Ord> ||
                  (! rstd::Impled<K, rstd::cmp::PartialOrd<K>> && NativeTreeOrder<K, K>);

template<typename K, typename Q>
concept TreeQuery = TreeKey<K> && (rstd::mtp::same_as<K, Q> ||
                                   (NativeTreeOrder<K, Q> && ! NativePartialOrder<Q, Q>));

export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMap;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapIter;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapIterMut;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapIntoIter;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapKeys;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapValues;
export template<typename K, typename V, typename A = ::alloc::Global>
class BTreeMapValuesMut;

export template<typename K, typename V, typename A>
class BTreeMapIter : public rstd::iter::Iterator::Members<BTreeMapIter<K, V, A>> {
    using TreeNode = Node<K, V, A>;
    using Frame    = BTreeMapFrame<const TreeNode>;

    Vec<Frame, A> front;
    Vec<Frame, A> back;
    usize         remaining;

    static constexpr bool push_nothrow =
        noexcept(rstd::mtp::declval<Vec<Frame, A>&>().push(Frame {}));

    void push_left(const TreeNode* node) noexcept(push_nothrow) {
        while (node != nullptr) {
            front.push(Frame { node, usize() });
            if (node->leaf) break;
            node = node->child(usize());
        }
    }

    void push_right(const TreeNode* node) noexcept(push_nothrow) {
        while (node != nullptr) {
            back.push(Frame { node, node->len });
            if (node->leaf) break;
            node = node->child(node->len);
        }
    }

public:
    using Item                                = rstd::tuple<rstd::ref<K>, rstd::ref<V>>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;

    BTreeMapIter(const TreeNode* root [[clang::lifetimebound]]
                 ,
                 usize len,
                 A     allocator = {}) noexcept(push_nothrow &&
                                            noexcept(rstd::alloc::clone_allocator(allocator)) &&
                                            rstd::mtp::noex_move_v<A>)
        : front(rstd::alloc::clone_allocator(allocator)),
          back(rstd::move(allocator)),
          remaining(len) {
        push_left(root);
        push_right(root);
    }

    auto next() -> Option<Item> {
        if (remaining == usize()) return None();
        for (;;) {
            auto& frame = front.last_mut().unwrap().get_mut();
            auto* node  = frame.node;
            if (node->leaf) {
                if (frame.index == node->len) {
                    front.pop();
                    continue;
                }
                usize index = frame.index++;
                --remaining;
                return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                                 rstd::ref<V>::from_ref(node->value(index))));
            }
            if (frame.index == node->len) {
                front.pop();
                continue;
            }
            usize index = frame.index++;
            push_left(node->child(index + usize(1)));
            --remaining;
            return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                             rstd::ref<V>::from_ref(node->value(index))));
        }
    }

    auto next_back() -> Option<Item> {
        if (remaining == usize()) return None();
        for (;;) {
            auto& frame = back.last_mut().unwrap().get_mut();
            auto* node  = frame.node;
            if (node->leaf) {
                if (frame.index == usize()) {
                    back.pop();
                    continue;
                }
                usize index = --frame.index;
                --remaining;
                return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                                 rstd::ref<V>::from_ref(node->value(index))));
            }
            if (frame.index == usize()) {
                back.pop();
                continue;
            }
            usize index = --frame.index;
            push_right(node->child(index));
            --remaining;
            return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                             rstd::ref<V>::from_ref(node->value(index))));
        }
    }

    auto size_hint() const -> rstd::iter::SizeHint { return { remaining, Some(usize(remaining)) }; }
    auto len() const -> usize { return remaining; }
};

export template<typename K, typename V, typename A>
class BTreeMapIterMut : public rstd::iter::Iterator::Members<BTreeMapIterMut<K, V, A>> {
    using TreeNode = Node<K, V, A>;
    using Frame    = BTreeMapFrame<TreeNode>;

    Vec<Frame, A> front;
    Vec<Frame, A> back;
    usize         remaining;

    static constexpr bool push_nothrow =
        noexcept(rstd::mtp::declval<Vec<Frame, A>&>().push(Frame {}));

    void push_left(TreeNode* node) noexcept(push_nothrow) {
        while (node != nullptr) {
            front.push(Frame { node, usize() });
            if (node->leaf) break;
            node = node->child(usize());
        }
    }

    void push_right(TreeNode* node) noexcept(push_nothrow) {
        while (node != nullptr) {
            back.push(Frame { node, node->len });
            if (node->leaf) break;
            node = node->child(node->len);
        }
    }

public:
    using Item                                = rstd::tuple<rstd::ref<K>, rstd::mut_ref<V>>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;

    BTreeMapIterMut(TreeNode* root [[clang::lifetimebound]]
                    ,
                    usize len,
                    A allocator = {}) noexcept(push_nothrow &&
                                               noexcept(rstd::alloc::clone_allocator(allocator)) &&
                                               rstd::mtp::noex_move_v<A>)
        : front(rstd::alloc::clone_allocator(allocator)),
          back(rstd::move(allocator)),
          remaining(len) {
        push_left(root);
        push_right(root);
    }

    auto next() -> Option<Item> {
        if (remaining == usize()) return None();
        for (;;) {
            auto& frame = front.last_mut().unwrap().get_mut();
            auto* node  = frame.node;
            if (node->leaf) {
                if (frame.index == node->len) {
                    front.pop();
                    continue;
                }
                usize index = frame.index++;
                --remaining;
                return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                                 rstd::mut_ref<V>::from_ref(node->value(index))));
            }
            if (frame.index == node->len) {
                front.pop();
                continue;
            }
            usize index = frame.index++;
            push_left(node->child(index + usize(1)));
            --remaining;
            return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                             rstd::mut_ref<V>::from_ref(node->value(index))));
        }
    }

    auto next_back() -> Option<Item> {
        if (remaining == usize()) return None();
        for (;;) {
            auto& frame = back.last_mut().unwrap().get_mut();
            auto* node  = frame.node;
            if (node->leaf) {
                if (frame.index == usize()) {
                    back.pop();
                    continue;
                }
                usize index = --frame.index;
                --remaining;
                return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                                 rstd::mut_ref<V>::from_ref(node->value(index))));
            }
            if (frame.index == usize()) {
                back.pop();
                continue;
            }
            usize index = --frame.index;
            push_right(node->child(index));
            --remaining;
            return Some(Item(rstd::ref<K>::from_ref(node->key(index)),
                             rstd::mut_ref<V>::from_ref(node->value(index))));
        }
    }

    auto size_hint() const -> rstd::iter::SizeHint { return { remaining, Some(usize(remaining)) }; }
    auto len() const -> usize { return remaining; }
};

export template<typename K, typename V, typename A>
class BTreeMapKeys : public rstd::iter::Iterator::Members<BTreeMapKeys<K, V, A>> {
    BTreeMapIter<K, V, A> inner;

public:
    using Item                                = rstd::ref<K>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    explicit BTreeMapKeys(BTreeMapIter<K, V, A> iter [[clang::lifetimebound]])
        : inner(rstd::move(iter)) {}
    auto next() -> Option<Item> {
        auto item = inner.next();
        if (item.is_none()) return None();
        return Some(item->template get<0>());
    }
    auto next_back() -> Option<Item> {
        auto item = inner.next_back();
        if (item.is_none()) return None();
        return Some(item->template get<0>());
    }
    auto size_hint() const -> rstd::iter::SizeHint { return inner.size_hint(); }
    auto len() const -> usize { return inner.len(); }
};

export template<typename K, typename V, typename A>
class BTreeMapValues : public rstd::iter::Iterator::Members<BTreeMapValues<K, V, A>> {
    BTreeMapIter<K, V, A> inner;

public:
    using Item                                = rstd::ref<V>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    explicit BTreeMapValues(BTreeMapIter<K, V, A> iter [[clang::lifetimebound]])
        : inner(rstd::move(iter)) {}
    auto next() -> Option<Item> {
        auto item = inner.next();
        if (item.is_none()) return None();
        return Some(item->template get<1>());
    }
    auto next_back() -> Option<Item> {
        auto item = inner.next_back();
        if (item.is_none()) return None();
        return Some(item->template get<1>());
    }
    auto size_hint() const -> rstd::iter::SizeHint { return inner.size_hint(); }
    auto len() const -> usize { return inner.len(); }
};

export template<typename K, typename V, typename A>
class BTreeMapValuesMut : public rstd::iter::Iterator::Members<BTreeMapValuesMut<K, V, A>> {
    BTreeMapIterMut<K, V, A> inner;

public:
    using Item                                = rstd::mut_ref<V>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    explicit BTreeMapValuesMut(BTreeMapIterMut<K, V, A> iter [[clang::lifetimebound]])
        : inner(rstd::move(iter)) {}
    auto next() -> Option<Item> {
        auto item = inner.next();
        if (item.is_none()) return None();
        return Some(item->template get<1>());
    }
    auto next_back() -> Option<Item> {
        auto item = inner.next_back();
        if (item.is_none()) return None();
        return Some(item->template get<1>());
    }
    auto size_hint() const -> rstd::iter::SizeHint { return inner.size_hint(); }
    auto len() const -> usize { return inner.len(); }
};

export template<typename K, typename V, typename A>
class BTreeMapIntoIter : public rstd::iter::Iterator::Members<BTreeMapIntoIter<K, V, A>> {
    ::alloc::vec::VecIntoIter<rstd::tuple<K, V>, A> inner;

public:
    using Item                                = rstd::tuple<K, V>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    explicit BTreeMapIntoIter(Vec<Item, A> entries): inner(rstd::move(entries)) {}
    auto next() -> Option<Item> { return inner.next(); }
    auto next_back() -> Option<Item> { return inner.next_back(); }
    auto size_hint() const -> rstd::iter::SizeHint { return inner.size_hint(); }
    auto len() const -> usize { return inner.len(); }
};

export template<typename K, typename V, typename A>
class [[safety::owner]] BTreeMap {
    friend struct BTreeMapTestAccess;

    using TreeNode = Node<K, V, A>;
    using Entry    = rstd::tuple<K, V>;

    Option<Box<TreeNode, A>> root;
    usize                    length;
    [[no_unique_address]]
    A allocator_;

    template<class Q>
    static constexpr bool lookup_nothrow = [] {
        if constexpr (rstd::panic_::can_unwind)
            return false;
        else if constexpr (rstd::mtp::same_as<K, Q> && rstd::Impled<K, rstd::cmp::Ord>)
            return noexcept(
                rstd::cmp::compare(rstd::mtp::declval<const K&>(), rstd::mtp::declval<const Q&>()));
        else
            return requires(const K& stored, const Q& key) {
                { (stored < key) ? true : false } noexcept;
                { (key < stored) ? true : false } noexcept;
            };
    }();
    static constexpr bool rebalance_nothrow = TreeNode::entries_nothrow &&
                                              TreeNode::edges_nothrow &&
                                              rstd::mtp::same_as<A, ::alloc::Global>;
    static constexpr bool insert_nothrow    = rebalance_nothrow && lookup_nothrow<K>;

    template<typename Q>
    static auto compare_keys(const K& stored, const Q& key) noexcept(lookup_nothrow<Q>)
        -> rstd::weak_ordering {
        if constexpr (rstd::mtp::same_as<K, Q> && rstd::Impled<K, rstd::cmp::Ord>) {
            return rstd::cmp::compare(stored, key);
        } else {
            if (stored < key) return rstd::weak_ordering::less;
            if (key < stored) return rstd::weak_ordering::greater;
            return rstd::weak_ordering::equivalent;
        }
    }

    struct Position {
        usize index;
        bool  found;
    };

    template<typename Q>
    static auto lower_bound(const TreeNode& node, const Q& key) noexcept(lookup_nothrow<Q>)
        -> Position {
        for (usize index {}; index < node.len; ++index) {
            auto order = compare_keys(node.key(index), key);
            if (order >= 0) return { index, order == 0 };
        }
        return { node.len, false };
    }

    auto root_node() noexcept -> TreeNode* { return root.is_some() ? root->get() : nullptr; }
    auto root_node() const noexcept -> const TreeNode* {
        return root.is_some() ? root->as_ptr().as_raw_ptr() : nullptr;
    }

    static void insert_edge(TreeNode&        node,
                            usize            index,
                            Box<TreeNode, A> edge,
                            usize            active) noexcept(TreeNode::edges_nothrow) {
        debug_assert(! node.leaf && active < usize(EDGE_COUNT) && index <= active);
        for (auto current = active; current > index; --current)
            node.move_edge(current - usize(1), current);
        node.write_edge(index, rstd::move(edge));
    }

    static auto remove_edge(TreeNode& node,
                            usize     index,
                            usize active) noexcept(TreeNode::edges_nothrow) -> Box<TreeNode, A> {
        debug_assert(! node.leaf && active <= usize(EDGE_COUNT) && index < active);
        auto removed = node.take_edge(index);
        for (auto current = index; current + usize(1) < active; ++current)
            node.move_edge(current + usize(1), current);
        return removed;
    }

    static void split_child(TreeNode&        parent,
                            usize            child_index,
                            Box<TreeNode, A> sibling) noexcept(rebalance_nothrow) {
        debug_assert(! parent.leaf && parent.len < usize(CAPACITY) && child_index <= parent.len);
        auto* child = parent.child(child_index);
        debug_assert(child->len == usize(CAPACITY));

        for (usize i {}; i < usize(B - 1); ++i) {
            auto entry = child->take_entry(usize(B) + i);
            sibling->write_entry(
                i, rstd::move(entry.template get<0>()), rstd::move(entry.template get<1>()));
        }
        sibling->len = usize(B - 1);

        if (! child->leaf) {
            for (usize i {}; i < usize(B); ++i)
                sibling->write_edge(i, child->take_edge(usize(B) + i));
        }

        auto middle = child->take_entry(usize(B - 1));
        child->len  = usize(B - 1);
        insert_edge(parent, child_index + usize(1), rstd::move(sibling), parent.len + usize(1));
        parent.insert_entry(child_index,
                            rstd::move(middle.template get<0>()),
                            rstd::move(middle.template get<1>()));
    }

    auto insert_non_full(TreeNode& start, K key, V value) noexcept(insert_nothrow)
        -> Result<Option<V>, rstd::alloc::AllocError> {
        TreeNode* node = rstd::addressof(start);
        for (;;) {
            auto [index, found] = lower_bound(*node, key);
            if (found) {
                auto stored = node->take_entry(index);
                V    old    = rstd::move(stored.template get<1>());
                node->write_entry(index, rstd::move(stored.template get<0>()), rstd::move(value));
                return Ok(Some(rstd::move(old)));
            }

            if (node->leaf) {
                node->insert_entry(index, rstd::move(key), rstd::move(value));
                ++length;
                return Ok(Option<V>());
            }

            auto* child = node->child(index);
            if (child->len == usize(CAPACITY)) {
                auto sibling = Box<TreeNode, A>::try_make_in(
                    rstd::alloc::clone_allocator(allocator_), child->leaf);
                if (sibling.is_err()) return Err(sibling.unwrap_err());
                split_child(*node, index, sibling.unwrap_unchecked());
                auto order = compare_keys(node->key(index), key);
                if (order == 0) {
                    auto stored = node->take_entry(index);
                    V    old    = rstd::move(stored.template get<1>());
                    node->write_entry(
                        index, rstd::move(stored.template get<0>()), rstd::move(value));
                    return Ok(Some(rstd::move(old)));
                }
                if (order < 0) ++index;
            }
            node = node->child(index);
        }
    }

    static void borrow_from_previous(TreeNode& parent,
                                     usize     child_index) noexcept(rebalance_nothrow) {
        debug_assert(! parent.leaf && child_index != usize() && child_index <= parent.len);
        auto* child   = parent.child(child_index);
        auto* sibling = parent.child(child_index - usize(1));
        debug_assert(child->len < usize(CAPACITY) && sibling->len >= usize(B));
        debug_assert(child->leaf == sibling->leaf);
        auto parent_entry  = parent.take_entry(child_index - usize(1));
        auto sibling_entry = sibling->remove_entry(sibling->len - usize(1));

        child->insert_entry(usize(),
                            rstd::move(parent_entry.template get<0>()),
                            rstd::move(parent_entry.template get<1>()));
        parent.write_entry(child_index - usize(1),
                           rstd::move(sibling_entry.template get<0>()),
                           rstd::move(sibling_entry.template get<1>()));

        if (! child->leaf) {
            auto edge = sibling->take_edge(sibling->len + usize(1));
            insert_edge(*child, usize(), rstd::move(edge), child->len);
        }
    }

    static void borrow_from_next(TreeNode& parent, usize child_index) noexcept(rebalance_nothrow) {
        debug_assert(! parent.leaf && child_index < parent.len);
        auto* child   = parent.child(child_index);
        auto* sibling = parent.child(child_index + usize(1));
        debug_assert(child->len < usize(CAPACITY) && sibling->len >= usize(B));
        debug_assert(child->leaf == sibling->leaf);
        auto parent_entry  = parent.take_entry(child_index);
        auto sibling_entry = sibling->remove_entry(usize());

        child->insert_entry(child->len,
                            rstd::move(parent_entry.template get<0>()),
                            rstd::move(parent_entry.template get<1>()));
        parent.write_entry(child_index,
                           rstd::move(sibling_entry.template get<0>()),
                           rstd::move(sibling_entry.template get<1>()));

        if (! child->leaf) {
            auto edge = remove_edge(*sibling, usize(), sibling->len + usize(2));
            insert_edge(*child, child->len, rstd::move(edge), child->len);
        }
    }

    static auto merge_children(TreeNode& parent, usize left_index) noexcept(rebalance_nothrow)
        -> TreeNode& {
        debug_assert(! parent.leaf && left_index < parent.len);
        debug_assert(parent.child(left_index)->leaf == parent.child(left_index + usize(1))->leaf);
        debug_assert(parent.child(left_index)->len + parent.child(left_index + usize(1))->len +
                         usize(1) <=
                     usize(CAPACITY));
        usize old_parent_len = parent.len;
        auto  right     = remove_edge(parent, left_index + usize(1), old_parent_len + usize(1));
        auto* left      = parent.child(left_index);
        auto  middle    = parent.remove_entry(left_index);
        usize right_len = right->len;

        left->insert_entry(
            left->len, rstd::move(middle.template get<0>()), rstd::move(middle.template get<1>()));
        while (right->len != usize()) {
            auto entry = right->remove_entry(usize());
            left->insert_entry(left->len,
                               rstd::move(entry.template get<0>()),
                               rstd::move(entry.template get<1>()));
        }

        if (! left->leaf) {
            usize first_edge = left->len - right_len;
            for (usize i {}; i <= right_len; ++i) {
                left->write_edge(first_edge + i, right->take_edge(i));
            }
            right->leaf = true;
        }
        return *left;
    }

    static auto remove_min(TreeNode& node) noexcept(rebalance_nothrow) -> Entry {
        if (node.leaf) return node.remove_entry(usize());
        auto* child = node.child(usize());
        if (child->len == usize(B - 1)) {
            if (node.edge(usize(1))->len >= usize(B))
                borrow_from_next(node, usize());
            else
                child = rstd::addressof(merge_children(node, usize()));
        }
        return remove_min(*child);
    }

    static auto remove_max(TreeNode& node) noexcept(rebalance_nothrow) -> Entry {
        if (node.leaf) return node.remove_entry(node.len - usize(1));
        usize child_index = node.len;
        auto* child       = node.child(child_index);
        if (child->len == usize(B - 1)) {
            if (node.edge(child_index - usize(1))->len >= usize(B))
                borrow_from_previous(node, child_index);
            else {
                child = rstd::addressof(merge_children(node, child_index - usize(1)));
            }
        }
        return remove_max(*child);
    }

    template<typename Q>
    static auto remove_from_internal(TreeNode& node,
                                     usize     index,
                                     const Q&  key) noexcept(rebalance_nothrow && lookup_nothrow<Q>)
        -> Option<Entry> {
        auto* left  = node.child(index);
        auto* right = node.child(index + usize(1));
        if (left->len >= usize(B)) {
            auto removed     = node.take_entry(index);
            auto predecessor = remove_max(*left);
            node.write_entry(index,
                             rstd::move(predecessor.template get<0>()),
                             rstd::move(predecessor.template get<1>()));
            return Some(rstd::move(removed));
        }
        if (right->len >= usize(B)) {
            auto removed   = node.take_entry(index);
            auto successor = remove_min(*right);
            node.write_entry(index,
                             rstd::move(successor.template get<0>()),
                             rstd::move(successor.template get<1>()));
            return Some(rstd::move(removed));
        }
        auto& merged = merge_children(node, index);
        return remove_from_node(merged, key);
    }

    template<typename Q>
    static auto remove_from_node(TreeNode& node,
                                 const Q&  key) noexcept(rebalance_nothrow && lookup_nothrow<Q>)
        -> Option<Entry> {
        auto [index, found] = lower_bound(node, key);
        if (found) {
            if (node.leaf) return Some(node.remove_entry(index));
            return remove_from_internal(node, index, key);
        }
        if (node.leaf) return None();

        auto* child = node.child(index);
        if (child->len == usize(B - 1)) {
            if (index != usize() && node.edge(index - usize(1))->len >= usize(B)) {
                borrow_from_previous(node, index);
            } else if (index != node.len && node.edge(index + usize(1))->len >= usize(B)) {
                borrow_from_next(node, index);
            } else if (index != node.len) {
                child = rstd::addressof(merge_children(node, index));
            } else {
                child = rstd::addressof(merge_children(node, index - usize(1)));
            }
        }
        return remove_from_node(*child, key);
    }

    void normalize_root() noexcept(rebalance_nothrow) {
        auto* current = root_node();
        if (current == nullptr || current->len != usize() || current->leaf) return;
        auto old_root  = rstd::move(*root.take());
        auto new_root  = old_root->take_edge(usize());
        old_root->leaf = true;
        root           = Some(rstd::move(new_root));
    }

    static void drain_node(Box<TreeNode, A> node, Vec<Entry, A>& output) {
        if (node->leaf) {
            while (node->len != usize()) output.push(node->remove_entry(usize()));
            return;
        }

        while (node->len != usize()) {
            auto child = remove_edge(*node.get(), usize(), node->len + usize(1));
            drain_node(rstd::move(child), output);
            output.push(node->remove_entry(usize()));
        }
        auto child = node->take_edge(usize());
        node->leaf = true;
        drain_node(rstd::move(child), output);
    }

public:
    USE_TRAIT(BTreeMap)

    BTreeMap(): BTreeMap(A {}) {}
    explicit BTreeMap(A allocator): root(None()), length(), allocator_(rstd::move(allocator)) {}
    BTreeMap(const BTreeMap&)            = delete;
    BTreeMap& operator=(const BTreeMap&) = delete;
    BTreeMap(BTreeMap&& other) noexcept
        : root(other.root.take()), length(other.length), allocator_(rstd::move(other.allocator_)) {
        other.length = usize();
    }
    BTreeMap& operator=(BTreeMap&& other) noexcept {
        if (this != rstd::addressof(other)) {
            clear();
            root         = other.root.take();
            length       = other.length;
            allocator_   = rstd::move(other.allocator_);
            other.length = usize();
        }
        return *this;
    }

    static auto make() -> BTreeMap { return {}; }
    static auto make_in(A allocator) -> BTreeMap { return BTreeMap(rstd::move(allocator)); }
    auto allocator() const noexcept [[clang::lifetimebound]] -> const A& { return allocator_; }

    auto len() const noexcept -> usize { return length; }
    auto is_empty() const noexcept -> bool { return length == usize(); }

    auto clone() const -> BTreeMap
        requires TreeKey<K> && rstd::Impled<K, rstd::clone::Clone> &&
                 rstd::Impled<V, rstd::clone::Clone>
    {
        auto result = make_in(rstd::alloc::clone_allocator(allocator_));
        auto source = iter();
        for (auto item = source.next(); item.is_some(); item = source.next()) {
            result.insert(rstd::as<rstd::clone::Clone>(*item->template get<0>()).clone(),
                          rstd::as<rstd::clone::Clone>(*item->template get<1>()).clone());
        }
        return result;
    }

    void clone_from(const BTreeMap& source)
        requires TreeKey<K> && rstd::Impled<K, rstd::clone::Clone> &&
                 rstd::Impled<V, rstd::clone::Clone>
    {
        *this = source.clone();
    }

    void clear() {
        root   = None();
        length = usize();
    }

    auto try_insert(K key, V value) noexcept(insert_nothrow)
        -> Result<Option<V>, rstd::alloc::AllocError>
        requires TreeKey<K>
    {
        if (root.is_none()) {
            auto first =
                Box<TreeNode, A>::try_make_in(rstd::alloc::clone_allocator(allocator_), true);
            if (first.is_err()) return Err(first.unwrap_err());
            root = Some(first.unwrap_unchecked());
        }
        if (root_node()->len == usize(CAPACITY)) {
            auto parent =
                Box<TreeNode, A>::try_make_in(rstd::alloc::clone_allocator(allocator_), true);
            if (parent.is_err()) return Err(parent.unwrap_err());
            auto sibling = Box<TreeNode, A>::try_make_in(rstd::alloc::clone_allocator(allocator_),
                                                         root_node()->leaf);
            if (sibling.is_err()) return Err(sibling.unwrap_err());
            auto new_root = parent.unwrap_unchecked();
            new_root->write_edge(usize(), rstd::move(*root.take()));
            new_root->leaf = false;
            split_child(*new_root.get(), usize(), sibling.unwrap_unchecked());
            root = Some(rstd::move(new_root));
        }
        return insert_non_full(*root_node(), rstd::move(key), rstd::move(value));
    }

    auto insert(K key, V value) noexcept(insert_nothrow) -> Option<V>
        requires TreeKey<K>
    {
        auto result = try_insert(rstd::move(key), rstd::move(value));
        if (result.is_err()) rstd::panic { "BTreeMap allocation failed" };
        return result.unwrap_unchecked();
    }

    template<typename Q>
    auto get(const Q& key) const noexcept(lookup_nothrow<Q>) [[clang::lifetimebound]]
    -> Option<rstd::ref<V>>
        requires TreeQuery<K, Q>
    {
        auto* node = root_node();
        while (node != nullptr) {
            auto [index, found] = lower_bound(*node, key);
            if (found) {
                return Some(rstd::ref<V>::from_ref(node->value(index)));
            }
            if (node->leaf) break;
            node = node->child(index);
        }
        return None();
    }

    template<typename Q>
    auto get_mut(const Q& key) noexcept(lookup_nothrow<Q>) [[clang::lifetimebound]]
    -> Option<rstd::mut_ref<V>>
        requires TreeQuery<K, Q>
    {
        auto* node = root_node();
        while (node != nullptr) {
            auto [index, found] = lower_bound(*node, key);
            if (found) {
                return Some(rstd::mut_ref<V>::from_ref(node->value(index)));
            }
            if (node->leaf) break;
            node = node->child(index);
        }
        return None();
    }

    template<typename Q>
    auto get_key_value(const Q& key) const noexcept(lookup_nothrow<Q>) [[clang::lifetimebound]]
    -> Option<rstd::tuple<rstd::ref<K>, rstd::ref<V>>>
        requires TreeQuery<K, Q>
    {
        auto* node = root_node();
        while (node != nullptr) {
            auto [index, found] = lower_bound(*node, key);
            if (found) {
                return Some(rstd::tuple<rstd::ref<K>, rstd::ref<V>>(
                    rstd::ref<K>::from_ref(node->key(index)),
                    rstd::ref<V>::from_ref(node->value(index))));
            }
            if (node->leaf) break;
            node = node->child(index);
        }
        return None();
    }

    template<typename Q>
    auto contains_key(const Q& key) const noexcept(lookup_nothrow<Q>) -> bool
        requires TreeQuery<K, Q>
    {
        return get(key).is_some();
    }

    template<typename Q>
    auto remove_entry(const Q& key) noexcept(rebalance_nothrow && lookup_nothrow<Q>)
        -> Option<Entry>
        requires TreeQuery<K, Q>
    {
        if (root.is_none()) return None();
        auto removed = remove_from_node(*root_node(), key);
        if (removed.is_some()) --length;
        normalize_root();
        return removed;
    }

    template<typename Q>
    auto remove(const Q& key) noexcept(rebalance_nothrow && lookup_nothrow<Q>) -> Option<V>
        requires TreeQuery<K, Q>
    {
        auto entry = remove_entry(key);
        if (entry.is_none()) return None();
        return Some(rstd::move(entry->template get<1>()));
    }

    auto first_key_value() const [[clang::lifetimebound]]
    -> Option<rstd::tuple<rstd::ref<K>, rstd::ref<V>>> {
        auto* node = root_node();
        if (node == nullptr || length == usize()) return None();
        while (! node->leaf) node = node->child(usize());
        return Some(
            rstd::tuple<rstd::ref<K>, rstd::ref<V>>(rstd::ref<K>::from_ref(node->key(usize())),
                                                    rstd::ref<V>::from_ref(node->value(usize()))));
    }

    auto last_key_value() const [[clang::lifetimebound]]
    -> Option<rstd::tuple<rstd::ref<K>, rstd::ref<V>>> {
        auto* node = root_node();
        if (node == nullptr || length == usize()) return None();
        while (! node->leaf) node = node->child(node->len);
        usize index = node->len - usize(1);
        return Some(rstd::tuple<rstd::ref<K>, rstd::ref<V>>(
            rstd::ref<K>::from_ref(node->key(index)), rstd::ref<V>::from_ref(node->value(index))));
    }

    auto pop_first() -> Option<Entry> {
        if (length == usize()) return None();
        auto entry = remove_min(*root_node());
        --length;
        normalize_root();
        return Some(rstd::move(entry));
    }

    auto pop_last() -> Option<Entry> {
        if (length == usize()) return None();
        auto entry = remove_max(*root_node());
        --length;
        normalize_root();
        return Some(rstd::move(entry));
    }

    auto iter() const noexcept(noexcept(
        BTreeMapIter<K, V, A>(nullptr,
                              usize {},
                              rstd::alloc::clone_allocator(rstd::mtp::declval<const A&>()))))
        [[clang::lifetimebound]] -> BTreeMapIter<K, V, A> {
        return { root_node(), length, rstd::alloc::clone_allocator(allocator_) };
    }
    auto iter_mut() noexcept(noexcept(
        BTreeMapIterMut<K, V, A>(nullptr,
                                 usize {},
                                 rstd::alloc::clone_allocator(rstd::mtp::declval<const A&>()))))
        [[clang::lifetimebound]] -> BTreeMapIterMut<K, V, A> {
        return { root_node(), length, rstd::alloc::clone_allocator(allocator_) };
    }
    auto keys() const [[clang::lifetimebound]] -> BTreeMapKeys<K, V, A> {
        return BTreeMapKeys<K, V, A>(iter());
    }
    auto values() const [[clang::lifetimebound]] -> BTreeMapValues<K, V, A> {
        return BTreeMapValues<K, V, A>(iter());
    }
    auto values_mut() [[clang::lifetimebound]] -> BTreeMapValuesMut<K, V, A> {
        return BTreeMapValuesMut<K, V, A>(iter_mut());
    }

    auto operator==(const BTreeMap& other) const noexcept(tree_eq_noexcept<K, V>) -> bool
        requires rstd::cmp::EqualityComparable<K> && rstd::cmp::EqualityComparable<V>
    {
        if (len() != other.len()) return false;
        auto left  = iter();
        auto right = other.iter();
        for (auto lhs = left.next(), rhs = right.next(); lhs.is_some();
             lhs = left.next(), rhs = right.next()) {
            if (! rstd::cmp::eq(*lhs->template get<0>(), *rhs->template get<0>()) ||
                ! rstd::cmp::eq(*lhs->template get<1>(), *rhs->template get<1>())) {
                return false;
            }
        }
        return true;
    }

    using IntoIter = BTreeMapIntoIter<K, V, A>;
    auto into_iter() && -> IntoIter {
        auto entries =
            Vec<Entry, A>::with_capacity_in(length, rstd::alloc::clone_allocator(allocator_));
        if (root.is_some()) drain_node(rstd::move(*root.take()), entries);
        length = usize();
        return IntoIter(rstd::move(entries));
    }
};

} // namespace alloc::collections

namespace rstd
{

template<typename K, typename V, typename A>
    requires Impled<K, fmt::Debug> && Impled<V, fmt::Debug>
struct Impl<fmt::Debug, ::alloc::collections::BTreeMap<K, V, A>>
    : ImplBase<::alloc::collections::BTreeMap<K, V, A>> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        fmt::DebugMap output(formatter);
        auto          iter = this->self().iter();
        for (auto entry = iter.next(); entry.is_some(); entry = iter.next())
            output.entry(*entry->template get<0>(), *entry->template get<1>());
        return output.finish();
    }
};

template<typename K, typename V, typename A>
    requires ::alloc::collections::tree_eq_noexcept<K, V>
struct Impl<cmp::PartialEq<::alloc::collections::BTreeMap<K, V, A>>,
            ::alloc::collections::BTreeMap<K, V, A>>
    : cmp::PartialEqFromOperator<::alloc::collections::BTreeMap<K, V, A>> {};

template<typename K, typename V, typename A>
    requires Impled<K, cmp::Eq> && Impled<V, cmp::Eq>
struct Impl<cmp::Eq, ::alloc::collections::BTreeMap<K, V, A>> {};

template<typename K, typename V, typename A>
    requires ::alloc::collections::TreeKey<K>
struct Impl<iter::FromIterator<tuple<K, V>>, ::alloc::collections::BTreeMap<K, V, A>>
    : ImplBase<::alloc::collections::BTreeMap<K, V, A>> {
    template<typename It>
    static auto from_iter(It iter) -> ::alloc::collections::BTreeMap<K, V, A> {
        auto map = ::alloc::collections::BTreeMap<K, V, A>::make();
        Impl<iter::Extend<tuple<K, V>>, ::alloc::collections::BTreeMap<K, V, A>>::extend(
            map, rstd::move(iter));
        return map;
    }
};

template<typename K, typename V, typename A>
    requires ::alloc::collections::TreeKey<K>
struct Impl<iter::Extend<tuple<K, V>>, ::alloc::collections::BTreeMap<K, V, A>>
    : ImplBase<::alloc::collections::BTreeMap<K, V, A>> {
    template<iter::has_next It>
    static void extend(::alloc::collections::BTreeMap<K, V, A>& map, It iterator) {
        for (auto item = iterator.next(); item.is_some(); item = iterator.next())
            extend_one(map, rstd::move(*item));
    }

    static void extend_one(::alloc::collections::BTreeMap<K, V, A>& map, tuple<K, V>&& item) {
        map.insert(rstd::move(item.template get<0>()), rstd::move(item.template get<1>()));
    }
};

template<typename K, typename V, typename A>
struct Impl<iter::IntoIterator, ::alloc::collections::BTreeMap<K, V, A>>
    : ImplBase<::alloc::collections::BTreeMap<K, V, A>> {
    using IntoIter = ::alloc::collections::BTreeMapIntoIter<K, V, A>;

    auto into_iter() -> IntoIter { return rstd::move(this->self()).into_iter(); }
};

template<typename K, typename V, typename A>
struct Impl<iter::IntoIterator, ref<::alloc::collections::BTreeMap<K, V, A>>>
    : ImplBase<ref<::alloc::collections::BTreeMap<K, V, A>>> {
    using IntoIter = ::alloc::collections::BTreeMapIter<K, V, A>;

    auto into_iter() -> IntoIter { return this->self().as_raw_ptr()->iter(); }
};

template<typename K, typename V, typename A>
struct Impl<iter::IntoIterator, mut_ref<::alloc::collections::BTreeMap<K, V, A>>>
    : ImplBase<mut_ref<::alloc::collections::BTreeMap<K, V, A>>> {
    using IntoIter = ::alloc::collections::BTreeMapIterMut<K, V, A>;

    auto into_iter() -> IntoIter { return this->self().as_raw_ptr()->iter_mut(); }
};

} // namespace rstd
