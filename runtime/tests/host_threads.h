// SPDX-License-Identifier: GPL-3.0-or-later
// What the tests ask the host about std::thread objects.
#pragma once
#include <windows.h>

#include <thread>
#include <vector>
#ifndef _WIN32
#include <pthread.h>
#ifdef __FreeBSD__
#include <pthread_np.h>
#endif

#include <ctime>
#include <new>
#include <nxwin_host.h>
#endif

// Joins every thread, but waits no longer than `ms` overall; false when that was not enough (call it again to go on).
inline bool join_threads(std::vector<std::thread>& ts, DWORD ms) {
#ifdef _WIN32
    std::vector<HANDLE> hs;
    for (auto& t : ts) hs.push_back(static_cast<HANDLE>(t.native_handle()));
    if (!hs.empty() && WaitForMultipleObjects(static_cast<DWORD>(hs.size()), hs.data(), TRUE, ms) == WAIT_TIMEOUT) return false;
    for (auto& t : ts) t.join();
#else
    timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += static_cast<long>(ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; ++until.tv_sec; }
    for (auto& t : ts) {
        if (!t.joinable()) continue;
        if (pthread_timedjoin_np(t.native_handle(), nullptr, &until) != 0) return false;
        new (&t) std::thread;       // joined behind its back: its destructor must not find a thread
    }
#endif
    return true;
}

// The Windows thread id of a running std::thread.
inline DWORD thread_id_of(std::thread& t) {
#ifdef _WIN32
    return GetThreadId(static_cast<HANDLE>(t.native_handle()));
#else
    return nxwin::thread_id_of(t.native_handle());
#endif
}
