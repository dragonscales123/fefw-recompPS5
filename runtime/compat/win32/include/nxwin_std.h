// SPDX-License-Identifier: GPL-3.0-or-later
// Parts of the C++20 library that the PS5 SDK's libc++ does not have.
#pragma once
#include <atomic>
#include <type_traits>
#ifndef __cpp_lib_atomic_ref
namespace std {
template <class T> class atomic_ref {
    T* p_;
    static constexpr int o(memory_order m) { return static_cast<int>(m); }
    static constexpr int on_failure(memory_order m) {
        return o(m == memory_order_acq_rel ? memory_order_acquire : m == memory_order_release ? memory_order_relaxed : m);
    }
public:
    using value_type = T;
    static constexpr size_t required_alignment = sizeof(T) > alignof(T) && !(sizeof(T) & (sizeof(T) - 1)) && sizeof(T) <= 16 ? sizeof(T) : alignof(T);
    static constexpr bool is_always_lock_free = __atomic_always_lock_free(sizeof(T), 0);
    explicit atomic_ref(T& v) : p_(&v) {}
    atomic_ref(const atomic_ref&) = default;
    atomic_ref& operator=(const atomic_ref&) = delete;
    bool is_lock_free() const { return is_always_lock_free; }
    T load(memory_order m = memory_order_seq_cst) const {
        remove_cv_t<T> r;
        __atomic_load(p_, &r, o(m));
        return r;
    }
    void store(T v, memory_order m = memory_order_seq_cst) const { __atomic_store(p_, &v, o(m)); }
    T exchange(T v, memory_order m = memory_order_seq_cst) const {
        remove_cv_t<T> r;
        __atomic_exchange(p_, &v, &r, o(m));
        return r;
    }
    bool compare_exchange_strong(T& e, T v, memory_order s, memory_order f) const { return __atomic_compare_exchange(p_, &e, &v, false, o(s), o(f)); }
    bool compare_exchange_weak(T& e, T v, memory_order s, memory_order f) const { return __atomic_compare_exchange(p_, &e, &v, true, o(s), o(f)); }
    bool compare_exchange_strong(T& e, T v, memory_order m = memory_order_seq_cst) const { return __atomic_compare_exchange(p_, &e, &v, false, o(m), on_failure(m)); }
    bool compare_exchange_weak(T& e, T v, memory_order m = memory_order_seq_cst) const { return __atomic_compare_exchange(p_, &e, &v, true, o(m), on_failure(m)); }
    T fetch_add(T v, memory_order m = memory_order_seq_cst) const { return __atomic_fetch_add(p_, v, o(m)); }
    T fetch_sub(T v, memory_order m = memory_order_seq_cst) const { return __atomic_fetch_sub(p_, v, o(m)); }
    T fetch_and(T v, memory_order m = memory_order_seq_cst) const { return __atomic_fetch_and(p_, v, o(m)); }
    T fetch_or(T v, memory_order m = memory_order_seq_cst) const { return __atomic_fetch_or(p_, v, o(m)); }
    T fetch_xor(T v, memory_order m = memory_order_seq_cst) const { return __atomic_fetch_xor(p_, v, o(m)); }
    operator T() const { return load(); }
    T operator=(T v) const { store(v); return v; }
    T operator++() const { return fetch_add(1) + 1; }
    T operator--() const { return fetch_sub(1) - 1; }
    T operator++(int) const { return fetch_add(1); }
    T operator--(int) const { return fetch_sub(1); }
    T operator+=(T v) const { return fetch_add(v) + v; }
    T operator-=(T v) const { return fetch_sub(v) - v; }
};
}  // namespace std
#endif
