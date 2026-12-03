#ifndef AETHER_PLATFORM_H
#define AETHER_PLATFORM_H

#include <stdint.h>
#include <stdlib.h>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #include <malloc.h>
  static inline double aether_now_ms(void) {
      static LARGE_INTEGER freq = {0};
      LARGE_INTEGER cnt;
      if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
      QueryPerformanceCounter(&cnt);
      return ((double)cnt.QuadPart * 1000.0) / (double)freq.QuadPart;
  }
  static inline void* aether_aligned_alloc(size_t align, size_t size) {
      return _aligned_malloc(size, align);
  }
  static inline void aether_aligned_free(void* p) {
      _aligned_free(p);
  }
#elif defined(__APPLE__)
  #include <mach/mach_time.h>
  static inline double aether_now_ms(void) {
      static mach_timebase_info_data_t tb = {0};
      if (tb.denom == 0) mach_timebase_info(&tb);
      return (double)mach_absolute_time() * ((double)tb.numer / (double)tb.denom) * 1e-6;
  }
  static inline void* aether_aligned_alloc(size_t align, size_t size) {
      void* p = NULL;
      if (posix_memalign(&p, align, size) != 0) return NULL;
      return p;
  }
  static inline void aether_aligned_free(void* p) { free(p); }
#else
  #ifndef _POSIX_C_SOURCE
  #define _POSIX_C_SOURCE 200809L
  #endif
  #include <time.h>
  static inline double aether_now_ms(void) {
      struct timespec ts;
      clock_gettime(CLOCK_MONOTONIC, &ts);
      return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
  }
  static inline void* aether_aligned_alloc(size_t align, size_t size) {
      size_t sz = (size + align - 1) & ~(align - 1);
      return aligned_alloc(align, sz);
  }
  static inline void aether_aligned_free(void* p) { free(p); }
#endif

#endif // AETHER_PLATFORM_H
