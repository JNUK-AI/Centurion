/**
 * @file __rb_tree.hpp
 * @brief Internal balanced binary search tree backing std::map, multimap, set, and multiset.
 */
#pragma once

#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>

namespace std::__detail {

/**
 * @brief Balanced AVL tree supporting unique and duplicate keys with bidirectional iterators.
 * @tparam Key Key type.
 * @tparam Value Stored value type.
 * @tparam KeyOfValue Functor extracting const Key& from const Value&.
 * @tparam Compare Strict weak ordering comparator on Key.
 * @tparam AllowMulti True for multimap/multiset, false for map/set.
 */
template <typename Key, typename Value, typename KeyOfValue, typename Compare, bool AllowMulti>
class __rb_tree {
public:
    struct node {
        Value value;
        node* parent = nullptr;
        node* left = nullptr;
        node* right = nullptr;
        int height = 1;

        template <typename... Args>
        explicit node(Args&&... args)
            : value(static_cast<Args&&>(args)...)
        {
        }
    };

    using value_type = Value;
    using key_type = Key;
    using size_type = size_t;
    using difference_type = ptrdiff_t;

    class iterator {
        const __rb_tree* __tree = nullptr;
        node* __node = nullptr;
        friend class __rb_tree;
        friend class const_iterator;

    public:
        using iterator_category = bidirectional_iterator_tag;
        using value_type = Value;
        using difference_type = ptrdiff_t;
        using pointer = Value*;
        using reference = Value&;

        iterator() noexcept = default;
        iterator(const __rb_tree* t, node* n) noexcept
            : __tree(t)
            , __node(n)
        {
        }

        reference operator*() const noexcept { return __node->value; }
        pointer operator->() const noexcept { return &__node->value; }

        iterator& operator++() noexcept
        {
            __node = __tree->__next(__node);
            return *this;
        }
        iterator operator++(int) noexcept
        {
            iterator tmp = *this;
            ++(*this);
            return tmp;
        }
        iterator& operator--() noexcept
        {
            __node = __node ? __tree->__prev(__node) : __tree->__max_node(__tree->__root);
            return *this;
        }
        iterator operator--(int) noexcept
        {
            iterator tmp = *this;
            --(*this);
            return tmp;
        }
        bool operator==(const iterator& rhs) const noexcept { return __node == rhs.__node; }
        bool operator!=(const iterator& rhs) const noexcept { return __node != rhs.__node; }
    };

    class const_iterator {
        const __rb_tree* __tree = nullptr;
        const node* __node = nullptr;
        friend class __rb_tree;

    public:
        using iterator_category = bidirectional_iterator_tag;
        using value_type = Value;
        using difference_type = ptrdiff_t;
        using pointer = const Value*;
        using reference = const Value&;

        const_iterator() noexcept = default;
        const_iterator(const __rb_tree* t, const node* n) noexcept
            : __tree(t)
            , __node(n)
        {
        }
        const_iterator(const iterator& it) noexcept
            : __tree(it.__tree)
            , __node(it.__node)
        {
        }

        reference operator*() const noexcept { return __node->value; }
        pointer operator->() const noexcept { return &__node->value; }

        const_iterator& operator++() noexcept
        {
            __node = __tree->__next(const_cast<node*>(__node));
            return *this;
        }
        const_iterator operator++(int) noexcept
        {
            const_iterator tmp = *this;
            ++(*this);
            return tmp;
        }
        const_iterator& operator--() noexcept
        {
            __node = __node ? __tree->__prev(const_cast<node*>(__node)) : __tree->__max_node(__tree->__root);
            return *this;
        }
        const_iterator operator--(int) noexcept
        {
            const_iterator tmp = *this;
            --(*this);
            return tmp;
        }
        bool operator==(const const_iterator& rhs) const noexcept { return __node == rhs.__node; }
        bool operator!=(const const_iterator& rhs) const noexcept { return __node != rhs.__node; }
    };

    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

private:
    node* __root = nullptr;
    size_type __size = 0;
    Compare __comp {};
    KeyOfValue __key {};

    static int __h(const node* n) noexcept { return n ? n->height : 0; }
    static void __update(node* n) noexcept
    {
        if (n) {
            const int hl = __h(n->left);
            const int hr = __h(n->right);
            n->height = (hl > hr ? hl : hr) + 1;
        }
    }
    static int __balance(const node* n) noexcept { return n ? (__h(n->left) - __h(n->right)) : 0; }

    node* __rotate_right(node* y) noexcept
    {
        node* x = y->left;
        node* t2 = x->right;
        x->right = y;
        y->left = t2;
        if (t2) {
            t2->parent = y;
        }
        x->parent = y->parent;
        if (!y->parent) {
            __root = x;
        } else if (y == y->parent->left) {
            y->parent->left = x;
        } else {
            y->parent->right = x;
        }
        y->parent = x;
        __update(y);
        __update(x);
        return x;
    }

    node* __rotate_left(node* x) noexcept
    {
        node* y = x->right;
        node* t2 = y->left;
        y->left = x;
        x->right = t2;
        if (t2) {
            t2->parent = x;
        }
        y->parent = x->parent;
        if (!x->parent) {
            __root = y;
        } else if (x == x->parent->left) {
            x->parent->left = y;
        } else {
            x->parent->right = y;
        }
        x->parent = y;
        __update(x);
        __update(y);
        return y;
    }

    void __rebalance_up(node* n) noexcept
    {
        while (n) {
            __update(n);
            const int b = __balance(n);
            if (b > 1) {
                if (__balance(n->left) < 0) {
                    __rotate_left(n->left);
                }
                n = __rotate_right(n);
            } else if (b < -1) {
                if (__balance(n->right) > 0) {
                    __rotate_right(n->right);
                }
                n = __rotate_left(n);
            }
            n = n->parent;
        }
    }

    static node* __min_node(node* n) noexcept
    {
        while (n && n->left) {
            n = n->left;
        }
        return n;
    }

    static node* __max_node(node* n) noexcept
    {
        while (n && n->right) {
            n = n->right;
        }
        return n;
    }

    static node* __next(node* n) noexcept
    {
        if (!n) {
            return nullptr;
        }
        if (n->right) {
            return __min_node(n->right);
        }
        node* p = n->parent;
        while (p && n == p->right) {
            n = p;
            p = p->parent;
        }
        return p;
    }

    static node* __prev(node* n) noexcept
    {
        if (!n) {
            return nullptr;
        }
        if (n->left) {
            return __max_node(n->left);
        }
        node* p = n->parent;
        while (p && n == p->left) {
            n = p;
            p = p->parent;
        }
        return p;
    }

    static void __destroy_subtree(node* n) noexcept
    {
        if (!n) {
            return;
        }
        __destroy_subtree(n->left);
        __destroy_subtree(n->right);
        delete n;
    }

    node* __clone_subtree(const node* src, node* parent)
    {
        if (!src) {
            return nullptr;
        }
        node* copy = new node(src->value);
        copy->parent = parent;
        copy->height = src->height;
        copy->left = __clone_subtree(src->left, copy);
        copy->right = __clone_subtree(src->right, copy);
        return copy;
    }

public:
    __rb_tree() = default;
    explicit __rb_tree(const Compare& comp)
        : __comp(comp)
    {
    }
    __rb_tree(const __rb_tree& other)
        : __size(other.__size)
        , __comp(other.__comp)
    {
        __root = __clone_subtree(other.__root, nullptr);
    }
    __rb_tree(__rb_tree&& other) noexcept
        : __root(other.__root)
        , __size(other.__size)
        , __comp(static_cast<Compare&&>(other.__comp))
    {
        other.__root = nullptr;
        other.__size = 0;
    }
    ~__rb_tree() noexcept { clear(); }

    __rb_tree& operator=(const __rb_tree& other)
    {
        if (this != &other) {
            __rb_tree tmp(other);
            swap(tmp);
        }
        return *this;
    }
    __rb_tree& operator=(__rb_tree&& other) noexcept
    {
        if (this != &other) {
            clear();
            __root = other.__root;
            __size = other.__size;
            __comp = static_cast<Compare&&>(other.__comp);
            other.__root = nullptr;
            other.__size = 0;
        }
        return *this;
    }

    void swap(__rb_tree& other) noexcept
    {
        node* r = __root;
        __root = other.__root;
        other.__root = r;
        size_type s = __size;
        __size = other.__size;
        other.__size = s;
        Compare c = __comp;
        __comp = other.__comp;
        other.__comp = c;
    }

    void clear() noexcept
    {
        __destroy_subtree(__root);
        __root = nullptr;
        __size = 0;
    }

    bool empty() const noexcept { return __size == 0; }
    size_type size() const noexcept { return __size; }
    Compare key_comp() const { return __comp; }

    iterator begin() noexcept { return iterator(this, __min_node(__root)); }
    const_iterator begin() const noexcept { return const_iterator(this, __min_node(__root)); }
    const_iterator cbegin() const noexcept { return begin(); }
    iterator end() noexcept { return iterator(this, nullptr); }
    const_iterator end() const noexcept { return const_iterator(this, nullptr); }
    const_iterator cend() const noexcept { return end(); }
    reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
    reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
    const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }

    node* __find_node(const Key& k) const
    {
        node* cur = __root;
        while (cur) {
            const Key& ck = __key(cur->value);
            if (__comp(k, ck)) {
                cur = cur->left;
            } else if (__comp(ck, k)) {
                cur = cur->right;
            } else {
                return cur;
            }
        }
        return nullptr;
    }

    template <typename K>
    node* __find_node_het(const K& k) const
    {
        node* cur = __root;
        while (cur) {
            const Key& ck = __key(cur->value);
            if (__comp(k, ck)) {
                cur = cur->left;
            } else if (__comp(ck, k)) {
                cur = cur->right;
            } else {
                return cur;
            }
        }
        return nullptr;
    }

    iterator find(const Key& k) { return iterator(this, __find_node(k)); }
    const_iterator find(const Key& k) const { return const_iterator(this, __find_node(k)); }
    template <typename K>
    iterator find_het(const K& k) { return iterator(this, __find_node_het(k)); }
    template <typename K>
    const_iterator find_het(const K& k) const { return const_iterator(this, __find_node_het(k)); }

    iterator lower_bound(const Key& k)
    {
        node* cur = __root;
        node* res = nullptr;
        while (cur) {
            if (!__comp(__key(cur->value), k)) {
                res = cur;
                cur = cur->left;
            } else {
                cur = cur->right;
            }
        }
        return iterator(this, res);
    }

    const_iterator lower_bound(const Key& k) const
    {
        node* cur = __root;
        node* res = nullptr;
        while (cur) {
            if (!__comp(__key(cur->value), k)) {
                res = cur;
                cur = cur->left;
            } else {
                cur = cur->right;
            }
        }
        return const_iterator(this, res);
    }

    iterator upper_bound(const Key& k)
    {
        node* cur = __root;
        node* res = nullptr;
        while (cur) {
            if (__comp(k, __key(cur->value))) {
                res = cur;
                cur = cur->left;
            } else {
                cur = cur->right;
            }
        }
        return iterator(this, res);
    }

    const_iterator upper_bound(const Key& k) const
    {
        node* cur = __root;
        node* res = nullptr;
        while (cur) {
            if (__comp(k, __key(cur->value))) {
                res = cur;
                cur = cur->left;
            } else {
                cur = cur->right;
            }
        }
        return const_iterator(this, res);
    }

    pair<iterator, iterator> equal_range(const Key& k) { return { lower_bound(k), upper_bound(k) }; }
    pair<const_iterator, const_iterator> equal_range(const Key& k) const { return { lower_bound(k), upper_bound(k) }; }

    size_type count(const Key& k) const
    {
        auto p = equal_range(k);
        size_type n = 0;
        for (auto it = p.first; it != p.second; ++it) {
            ++n;
        }
        return n;
    }

    bool contains(const Key& k) const { return __find_node(k) != nullptr; }

    template <typename... Args>
    pair<iterator, bool> emplace(Args&&... args)
    {
        node* fresh = new node(static_cast<Args&&>(args)...);
        const Key& fk = __key(fresh->value);
        if (!__root) {
            __root = fresh;
            __size = 1;
            return { iterator(this, fresh), true };
        }
        node* cur = __root;
        node* parent = nullptr;
        bool goLeft = false;
        while (cur) {
            parent = cur;
            const Key& ck = __key(cur->value);
            if (__comp(fk, ck)) {
                cur = cur->left;
                goLeft = true;
            } else if (__comp(ck, fk)) {
                cur = cur->right;
                goLeft = false;
            } else if constexpr (!AllowMulti) {
                delete fresh;
                return { iterator(this, cur), false };
            } else {
                cur = cur->right;
                goLeft = false;
            }
        }
        fresh->parent = parent;
        if (goLeft) {
            parent->left = fresh;
        } else {
            parent->right = fresh;
        }
        ++__size;
        __rebalance_up(parent);
        return { iterator(this, fresh), true };
    }

    pair<iterator, bool> insert(const Value& v) { return emplace(v); }
    pair<iterator, bool> insert(Value&& v) { return emplace(static_cast<Value&&>(v)); }

    iterator erase(const_iterator pos)
    {
        node* z = const_cast<node*>(pos.__node);
        if (!z) {
            return end();
        }
        node* succ = __next(z);
        node* startRebalance = nullptr;
        auto transplant = [&](node* u, node* v) {
            if (!u->parent) {
                __root = v;
            } else if (u == u->parent->left) {
                u->parent->left = v;
            } else {
                u->parent->right = v;
            }
            if (v) {
                v->parent = u->parent;
            }
        };
        if (!z->left) {
            startRebalance = z->parent;
            transplant(z, z->right);
        } else if (!z->right) {
            startRebalance = z->parent;
            transplant(z, z->left);
        } else {
            node* y = __min_node(z->right);
            if (y->parent != z) {
                startRebalance = y->parent;
                transplant(y, y->right);
                y->right = z->right;
                y->right->parent = y;
            } else {
                startRebalance = y;
            }
            transplant(z, y);
            y->left = z->left;
            y->left->parent = y;
        }
        delete z;
        --__size;
        __rebalance_up(startRebalance);
        return iterator(this, succ);
    }

    size_type erase(const Key& k)
    {
        size_type removed = 0;
        while (node* n = __find_node(k)) {
            erase(const_iterator(this, n));
            ++removed;
            if constexpr (!AllowMulti) {
                break;
            }
        }
        return removed;
    }
};

} // namespace std::__detail
