/* SDL-free Android shim for gba-ds's android.h when building inside AzaharVR on Quest. */
#ifndef GBADS_ANDROID_H
#define GBADS_ANDROID_H
static inline void android_pin_worker_thread(const char* what) {
    (void)what;
}
#endif
