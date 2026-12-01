/**
 * @file src/_nxdk_compat/include/sys/time.h
 * @brief Share the real Xbox wall clock with dependency and lwIP code.
 */
#pragma once

#ifndef LWIP_TIMEVAL_PRIVATE
  /** @brief Use the timeval defined here when lwIP's socket header is included later. */
  #define LWIP_TIMEVAL_PRIVATE 0
#endif

#ifdef __cplusplus
extern "C" {
#endif
#if !LWIP_TIMEVAL_PRIVATE
  /** @brief Unix timestamp with microsecond resolution, matching lwIP's socket ABI. */
  struct timeval {
    long tv_sec;  ///< Seconds since the Unix epoch.
    long tv_usec;  ///< Microseconds within the second.
  };
#endif

  /**
   * @brief Read the Xbox wall clock as a Unix timestamp.
   *
   * @param value Timestamp destination.
   * @param timezone Unused legacy timezone argument; must be NULL.
   * @return Zero on success or -1 with errno on invalid arguments.
   */
  int gettimeofday(struct timeval *value, void *timezone);
#ifdef __cplusplus
}
#endif
